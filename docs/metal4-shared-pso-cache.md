# Metal 4 PSO 磁盘缓存：共用实现，不共用产物

## 什么时候加入

- 2026-12-23 15:15（北京），`557adeb`：Mac 与 iPhone 共用进程内的渲染管线去重、描述符清单和后台预热。描述符是管线配方，已有 `metallib` 也不等于已有设备本地 PSO 二进制。重启后只读描述符仍可调用编译器。
- 当日 22:31，`5dc6c3d`：在已有 `G3MetalPipelines` 中接入 `G3MetalArchive`，参考 nxnative `ae275e9e` 的 `CaptureBinaries`/epoch/直接查归档。归档保存 Metal 实际编译出的渲染和计算 PSO。工程两端原已编译归档源码，但普通入口只给 iPhone 配置了磁盘归档。
- 当日 22:36，`cb84bfd`：iPhone 改用原有的 `Documents/shader-cache` 位置，并为 Files 可见文件加入应用私有收据、自有文件校验和私有快照。iPhone 的三处路径、匹配身份、正常开关与首战诊断隔离在本改动中均保持原样。

## Mac / iPhone 共用两个独立开关

| 设置 | 控制内容 | 普通 Play 默认 | 跑分、首战诊断或独立探针默认 |
| --- | --- | --- | --- |
| `G3_PSO_ARCHIVE=0/1` | 读取已有 Metal 二进制，捕获及写入新的二进制 | 开 | 关 |
| `G3_PSO_MANIFEST=0/1` | 读同一 TSV，启动时后台预热已见过的描述 | 开 | 关 |

`0` 关、`1` 开，其他进程环境值按关处理；iPhone 可在 `Documents/env.txt` 中设置（只接受 `0`/`1`，已存在的启动环境优先），Mac 设置实际游戏进程环境。旧 Mac 专用开关不读、不提供别名。

按 nxnative 的 manifest 做法，`G3_PSO_MANIFEST=0` 不从磁盘启动预热，但普通 Play 仍在运行时记录成功的描述。写入时在独立的非阻塞文件租约下合并 TSV 旧行和本轮新行，不截掉本轮没遇到的旧行（仍受原文件/条数预算限制），不因此编译旧行。默认关闭的跑分、首战诊断和独立探针如果两项均未开启，不读取或创建缓存目录；显式开启任一功能才使用对应的本机缓存。两项都关时，两端仍按需编译，成功的可编码 render/compute PSO 继续在进程内去重与使用；普通 Play 的运行时 TSV 记录不因两项都关而停止。

归档开启用原有的本机存储和身份校验：Mac `~/Library/Caches/GOW3Metal4/mac-metal4-pso-v1`、iPhone `Documents/shader-cache` 与私有 Caches 收据。二进制关闭不读取或改写 `pso_archive` 和私有归档收据；同一份设备本地 `shader-cache/pso_user.tsv` 仍可执行独立预热。归档或 TSV 不可用时继续照原描述按需编译，互不作为开启条件。旧 Mac `pipeline-manifest-v1.json` 整文件读取、写入和迁移逻辑已删除。TSV 内原有的单行序列化与 key 保留，格式、库/设备身份与已存在的共享缓存均兼容。

两端实际复用同一描述符键/队列、局部 Metal 编译、二进制捕获/回读、大小上限和普通编译回退。Mac 单独按平台/SDK/Clang、系统确切 build（Apple GPU 驱动随系统发布）、Metal 设备架构/名称/registry ID、实际 guest/supplement metallib 的内容及描述符 ABI 匹配；系统、工具链、库或设备变了均可失效。仍要求 Metal 4 设备与 API 接受归档。禁止把归档作为跨平台拷贝或发布物，不把它与按 SDK 生成的 metallib 混淆。Apple 文档：[MTL4Archive](https://developer.apple.com/documentation/metal/mtl4archive)、[MTL4PipelineDataSetSerializer](https://developer.apple.com/documentation/metal/mtl4pipelinedatasetserializer)。

首次缺失、读取未就绪、文件损坏、匹配失败、失效收据、Metal 拒绝或另一 Mac 进程持有归档锁时仍按原描述符编译；能安全捕获的 miss 可在后台写出新归档，不能则使用原编译器。保留真实渲染、反射与错误处理。正常运行不等待磁盘队列；极早首次需求仍可能编译，不能假定每次启动第一帧都命中。

## 实测范围

在 Mac mini Apple M2，macOS 27.2（26B123）、Xcode 27.2（27B52），运行 `python3 tests/test_ios_pipelines.py`。独立进程、临时独立 Caches、Metal API Validation，非游戏、非真机 iPhone。

| 路径 | Binary render / compute hit | 捕获编译 / 新归档 | 普通编译 render / compute |
| --- | ---: | ---: | ---: |
| 两开关关闭 / 跑分未指定 | 0 / 0 | 0 / 0 | 1 / 1 |
| 普通 Play 无变量冷启 | 0 / 0 | 2 / 1 | 0 / 0 |
| 暖开，两项开（普通 Play 默认）或仅二进制开 | 1 / 1 | 0 / 0 | 0 / 0 |
| 暖开，仅 TSV 预热开 | 0 / 0 | 0 / 0 | 启动时 1 / 1，按需再请求 0 / 0 |
| 更改库身份、损坏归档、移入 iPhone 存储布局的完整归档与收据 | 各 0 / 0 | 各 2 / 1 | 各 0 / 0 |
| 租约占用、路径符号链接 | 各 0 / 0 | 各 0 / 0 | 各 1 / 1 |

二进制暖开测试将普通编译器设成失败，仅开二进制时启动不预热，实际需求才归档命中。用同一个暖目录关闭两项时启动零编译，按需各编译一次，随后在内存复用，已存在归档的字节不变。测试的旧 JSON 是与本机身份匹配的有效哨兵，使用会导致启动编译，实测未发生且时间戳、inode、内容不变。逐字节对比各路径的 16×16 BGRA 渲染结果和 16 个计算结果，均一致，并各自与固定期望值比较。也重跑原 iPhone 启动策略对应的 Files 布局、收据、损坏/导入/软链接、历史清单与并发预热夹具，及 iPhoneOS arm64 SDK 两种 Play 配置（普通、首战诊断）编译。没有 iPhone 真机、整场景启动耗时或 FPS 结论。

### 现场着色器变体

nxnative 主线 fc8334dbd 的 `dm/gfx/nvn/nvn_mtl.m` 用带实际阶段身份的
长期描述记录、下一进程的准备队列及 Metal 4 二进制档案；它的常规阶段
来自离线 metallib，并没有移植项目当前这种 PS4 GCN 现场变体。这里复用
同一份既有 `pso_user.tsv`、`pso_archive`、启动准备和开关，不增加第二套
PSO 缓存。正式 Play 默认策略不变；关闭 `G3_PSO_ARCHIVE` 不启用现场变体
持久化，`G3_PSO_MANIFEST` 只决定是否在准备步骤读 TSV、恢复对应库和 PSO。

新伴随缓存只在系统私有 Caches 中保存当前 Play 已成功绑定资源并编码过
draw 的 GCN 特化和 MSL 源码，不写入 Files 可见的目录或配套图形包。
身份包含已验证配套图形包、原程序阶段与实际代码、序列化特化、源内容、
设备、OS/驱动、SDK、编译链和可执行文件构建 UUID。相同装包重启可复用，
更新或重建产生另一 UUID 时，现场变体档位按冷缓存处理；不改常规 PSO namespace。采用确定的 Metal 导出名以及完整、验证过的
管线描述，不能用进程 token 或程序 ID 单独命中。恢复变体仍走原代码检查、
GCN 实时资源兼容判断、重新绑定、反射和 draw 检查。无效、损坏、没有可用记录
时按原路径准备；普通离线和未被接纳的现场库仍使用原来的路径。

公开 Metal API 不能把普通运行时 `MTLLibrary` 任意回存成离线库。
下一进程会从保存的 MSL 准备实际 Metal 库对象（清系统编译缓存后该
准备可能仍有库编译成本），但无需重新做 GCN→MSL；同一绑定状态的
PSO 只有 Metal 真正从 archive 返回时才算二进制命中。既有日志/诊断会
把库创建、现场 GCN 翻译、PSO 二进制命中和普通绘制分开记录。
