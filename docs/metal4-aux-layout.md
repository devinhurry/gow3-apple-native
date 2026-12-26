# Metal 4 着色器常量布局设计建议

2026-12-26，关联 [Issue #1](https://github.com/devinhurry/gow3-macos-arm64/issues/1)。
本文记录对现有实现的核对和建议，自动校验及布局编号尚未接入。

**每种布局只定义一次。编译时核对字段，选定函数后确定写法，绘制时只填本次的值。**
从 GNM 状态和渲染目标取得视口、尺寸及资源。布局由着色器生成方式和实际编译产物决定。
新游戏若沿用已有布局，就能复用写入代码。新增布局只需在对应转换器及其宿主接口中定义和验证。

## 为什么要分开处理布局和函数

同一个 `AuxData` 名称、同一个 Metal 缓冲区槽位，甚至同一个库内，都能出现不同布局。
在 `21c732` 中逐个反汇编主库和补充库的 AIR 函数，按参数槽位、结构体大小、对齐和
完整成员记录分组，得到如下结果。两种结构体都位于槽位 0，均要求 16 字节对齐。

| 函数声明 | 主库 | 补充库 | Metal 结构体大小 | 关键字段的字节偏移 |
|---|---:|---:|---:|---|
| 带场景尺寸的转换布局 | 1,249 | 364 | 656 | 物理尺寸 124，逻辑尺寸 128，逻辑图像尺寸数组 132 |
| PS4Recomp 的 GCN 布局 | 0 | 1 | 288 | 缓冲区长度数组 56 |
| 未声明 `AuxData` | 114 | 73 | — | 其他参数照常按各自的绑定处理 |

统计单位是两个库的 1,801 个函数条目，包含两库间的同名条目。没有统计
`prebake.bin` 内的特化库、独立显示库或现场编译结果。声明某个字段也不等于读取了它。
这组数据足以支持相同布局共用写法，未来遇到新布局要单独验证。

复核时用 [metal_exports.py](../packaging/ios/metal_exports.py) 的 `_records` 分别列出
`guest.metallib` 和 `native.plist` 中 `library` 的条目，再用 `metal-opt -S` 读取每个条目的 AIR。
对 `air.arg_type_name` 为 `AuxData` 的参数，比较 `air.location_index`、`air.arg_type_size`、
`air.arg_type_align_size` 和解引用后的 `air.struct_type_info` 全部成员。缺失成员信息应单独报错。

首战旧代码按 32 位字下标 29、30 写入尺寸，实际覆盖了 `buf_offsets2` 的后四字节和
`motion_param`。着色器读取的 `scene_size` 和 `logical_scene_size` 位于 31、32，仍然为零。
每一笔写入都在分配范围内，单查越界发现不了这类错误。

注意区分字段占用的空间、Metal 要求的大小和宿主分配的空间。
[转换器的 PushData](../gpu/shadps4/shader_recompiler/resource.h) 有 644 字节有效数据，
Metal 对齐后为 656 字节，[宿主](../packaging/ios/GuestAux.h) 为它预留 768 字节。
强制三个大小相等会误报，只检查容量又会漏掉[首战场景尺寸写错字段](ios-shadow-handoff-20261226.md)。
核对时要明确哪些字段打包在一起。例如宿主的 40 字节缓冲区偏移表在 Metal 中拆成
两个 `uint4` 和一个 `uint2`。按这种映射核对类型、偏移、数组长度和步长，再检查绑定地址对齐、容量和相邻区域的边界。

## 两个仓库各解决什么问题

### ps4-native-mac 让调用方按字段写值

GCN 编译器公开 [gcn_push_data](https://github.com/manjarqo/ps4-native-mac/blob/40062a1a9fb4dfa06d14e2a4447f8800ec963181/3rdparty/gcn-recompiler/include/gcn_recompiler.h#L592-L604)，
[绘制代码](https://github.com/manjarqo/ps4-native-mac/blob/40062a1a9fb4dfa06d14e2a4447f8800ec963181/pkg/runtime/modules/libSceGnmDriver/ps4_gnm_draw.mm#L5623-L5629)
直接写 `pd.buf_sizes[bb.buffer_slot]`。[编译期检查](https://github.com/manjarqo/ps4-native-mac/blob/40062a1a9fb4dfa06d14e2a4447f8800ec963181/3rdparty/gcn-recompiler/src/api/gcn_recompiler.cpp#L1671-L1672)
确认长度表偏移，[提交前](https://github.com/manjarqo/ps4-native-mac/blob/40062a1a9fb4dfa06d14e2a4447f8800ec963181/pkg/runtime/modules/libSceGnmDriver/ps4_gnm_push_data.h)将 280 字节补齐到 288。

本项目的[几何绘制](../packaging/ios/Geometry.inc)和[计算](../packaging/ios/Compute.inc)共四处写 `14+i`。
当前 `14 × 4 = 56` 正确。[图形](../packaging/ios/LiveShader.cpp)和[计算](../packaging/ios/ComputeShader.cpp)转换时也检查了槽号与下标相等。
把写入集中到 `buf_sizes[slot]` 后，调用方只需关心哪个缓冲区有多少字节。

### nxnative 让打包工具和宿主共用定义

宿主包含 [dmsh_abi.h](https://github.com/seedds/nxnative/blob/0c679a982d70d043a5d824ca625557f18e237d4c/dm/gfx/nvn/dmsh_abi.h)，
[离线工具](https://github.com/seedds/nxnative/blob/0c679a982d70d043a5d824ca625557f18e237d4c/dm/gfx/tools/dmsh_abi.py)严格读取同一份定义，修改布局会改变构建指纹。
[着色器反射信息](https://github.com/seedds/nxnative/blob/0c679a982d70d043a5d824ca625557f18e237d4c/dm/gfx/nvn/nvn_refl.m)
在加载时转成绑定记录。我们已有的 [BindingPlan](../packaging/ios/BindingPlan.h) 也会缓存资源绑定信息，可以把验证过的布局编号一并存进去。

PS4 的寄存器和描述符继续按 GNM 解释。nxnative 的 NVN 驱动常量表无需引入。
通用性来自共享布局规则和绑定流程。游戏专用的分辨率策略、图像尺寸和材质选择留在调用侧。

## 建议的接入顺序

1. **先消除散落的偏移。** GCN 路径以固定版本的 `gcn_push_data` 为准。几何与计算共用具名写入和边界检查。
   保留转换布局独立的场景参数写法。针对自有转换器，让 [SPIR-V 生成器](../gpu/shadps4/shader_recompiler/backend/spirv/spirv_emit_context.cpp)
   和宿主从同一份字段定义取得偏移。接口只传宽高、长度等值，区分 GCN 缓冲区编号、统一描述符编号和 Metal 槽位。
2. **在打包时核对最终产物。** [metal_exports.py](../packaging/ios/metal_exports.py) 已解析 AIR，
   可在同一次解析中核对成员记录。将验证过的相同布局合并，每个函数只关联布局编号和所需资源。
   把布局版本纳入着色器缓存和打包校验。缺失必需字段、重叠、类型或版本不符时停止打包，
   报出库、阶段、函数、字段及期望值和实际值。只有明确未使用该块的函数才可标记为无此参数。
   旧图形包可从原有编译产物离线提取并验证布局，再重新打包。运行时遇到缺少布局记录的旧包，明确提示需要重新打包。
3. **在最终选定函数后绑定。** 先解析别名、变体与库，再以库的内容标识、阶段、实际入口和布局版本确定写法。
   沿用已有的管线绑定计划缓存。现场编译在生成 SPIR-V 时可读出[成员偏移和数组步长](https://github.com/KhronosGroup/SPIRV-Cross/blob/aa217aeb6c9f0ace7a0ab233b28807edf45eb165/spirv_cross.hpp#L506-L507)，
   创建 Metal 4 管线时核对最终可见的[成员字节偏移](https://developer.apple.com/documentation/metal/mtlstructmember/offset)。
   新特化必须重新校验。绘制时仅刷新值，禁止按游戏名、着色器 ID 或结构体名字猜测布局。

## 验收

- 用无游戏资产的测试构造同名同槽、字段不同的两个函数，以及一个无此参数的函数。别名解析和缓存命中必须取对写法。
- 故意把宿主写入位置从 124 改为 116，保持总大小不变，检查构建是否拒绝。另测数组步长错误、对齐不足、版本不符和缺失字段。
- 同一管线连续切换尺寸，检查上一帧参数未被覆盖。用不同的物理和逻辑尺寸验证比例，避免把 1:1 当作所有游戏的规则。
- 分别验证几何、后处理、计算和首次编译。保留真实游戏的[最终画面对照](ios-shadow-stencil-opval-20261226.md)，并另做真机回归。
