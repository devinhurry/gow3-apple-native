# GOW3 首战阴影缺失 · 交接文档（2026-12-26 更新）

> 状态：**阴影未确认修复**。Mac 实验宿主已定位根因并验证 mask 恢复，
> 但 iOS 真机实验包 `68bb087` Gary 反馈阴影好像仍未修复。
> 本文档区分「已证实 / 推测 / 未验证」，接手者不要把实验结论当交付结论。

## 1. 现状

- 仓库 `devinhurry/gow3-macos-arm64`，Mac 本地 `$REPO`。
- `main = a987175`：含音频 QoS 修复（`a3b31a5` producer 线程 USER_INTERACTIVE、
  `a987175` 全部 guest 线程 USER_INTERACTIVE，对齐 nxnative）。
  Gary 真机反馈音频好转（未量化，filler 占比待新日志对比，修复前 35–39%）。
- 实验分支 `exp/shadow-stencil-opval`，提交 `68bb087`
  「ios: stencil Replace reference uses OPVAL when compare is Always (exp)」，
  从 main 建，含音频修复。已推 GitHub 并拉本地。
- 实验包：`/Volumes/Example/GOW3/iOS/68bb087-exp-shadow-build28-21c732/`
  `GOW3-CUSA01740-exp-shadow-68bb087.ipa`（未签名 39,515,179 字节，
  SHA-256 `6e1926a106b367cc019f10d2cc822995a993e66e58d628178085754888f8a4eb`），
  Gary 用 `$LOCAL_SIGN_SCRIPT` 签名（大内存权限）后传 pgyer
  `[已移除测试包下载链接]`。
  Build 28（build.py 硬编码，与主线同号同 bundle，覆盖安装），shaders `21c732` 不变。
- **Gary 真机反馈（2026-12-26 11:08）：阴影好像还没有修复。**
  具体场景/机位/分辨率（540p/720p）未记录，待确认。
- 阴影根因文档（实验分支内）：`docs/ios-shadow-stencil-opval-20261226.md`。

## 2. 完整证据链（Mac 实验宿主，已证实）

实验宿主：`/Volumes/Example/GOW3/_build/gaia-producer-evidence-offline/`
（capture43 副本 + 环形记录 + drive-blind.py 盲按键进世界）。
约束全程遵守：不额外 Store、不拆 pass、不全量读回、不加 GPU 等待，
texel 统计在既有 drain 点做。

1. **Producer 无问题**：frame 10534，receiver 以 slot 1 读入 2048²
   Depth32Float_Stencil8（root 13、generation 468、compare LessEqual）之前，
   同 root 已有 2110 次深度写入（`gaia-producer-summary root_depth_writes=2110`，
   root_gen_writes 持续增长）。四项判据（同轮/同物理区间和代次/早于读取/
   确实深度写入）全过。角色确实往地面读的那张图集写了。
   - 之前证据行不触发是探针谓词 bug（`ib.contents` 恒 null），与阴影无关。
2. **图集有内容**：证据帧 drain 后统计，82% clear=1.0、15% 为 0（未用 tile）、
   约 2.8%（~1850/65536 采样）是 (0, 0.44] 的 caster 深度，值域合理。
   内容集中在左上约 768×768，与 cascade1 子矩形（约 552×885）吻合。
3. **Mask 通道一致**：阴影因子写 B 通道，D2 消费者经
   `shader_r_swizzle=4`（MTLTextureSwizzleBlue）读 B。compare 强制 Never 时
   B 通道约 4% 覆盖区变黑，链路通。基线 mask 四通道全 255（恒全亮）。
4. **Receiver PS 公式**（AIR 反汇编 `g3_3af97853811d0c07_0`）：
   `t = texture(fs_img0, attr0.xy).r`（线性深度，量级几十）；
   由 t、x_ndc、y_ndc 与常量 c0–c23 算 pixX/pixY/ref；
   pix 越界输出 1.0，否则 `sample_compare(fs_img1, UV=(pixX/W, pixY/H), ref)`，
   W/H = AuxData logical_image_sizes[3]（word36，2048）。
5. **Compute 复现**：按公式复现预测约 38,924–40,098 in-bounds 像素应为阴影，
   但实际 mask 全亮。常量扰动 A/B（ref+10、pixX−500、pixY−500、aux 改值）
   全部无变化 → 嫌疑转到 PS 实际输入/stencil 覆盖。
6. **Debug PS 实测**：t、pixX、pixY、ref 编码进 mask 四通道。
   t 采样无误，pix 与手算一致；stencil 覆盖区内 pix 全部越界，
   复现的 39k 阴影像素不在 stencil 覆盖区内——这解释了「复现预测有影、
   实际全亮」。
7. **Stencil 根因判定**：深度 prepass 三类标记 TESTVAL=0xff（5 draw）/
   0x81（10）/0x01（81），OPVAL 恒为 1，pass op=3（host 映射 Replace），
   compare=Always。GCN 的 Replace 写 OPVAL（`c[0x10c]` 最高字节），
   Metal 的 Replace 写 reference，host 把 reference 设成了 TESTVAL
   （最低字节）。地面被标 0xff，receiver stencil 测试
   `Greater, ref=95, mask=95` 恰好排除 0xff 类，阴影落点全在该类区域。
8. **A/B 验证**（每轮同 checkpoint，bench autosample）：
   - 原始：mask 全 255，阴影 0
   - 放宽 OOB 限值 / mask 清零：仍无阴影
   - receiver 关 stencil（Always）：阴影 38,930 ≈ 复现 38,954
   - receiver compare 改 GreaterEqual：42,730 ≈ 复现 42,746（诊断用，非修复）
   - **producer reference 改 OPVAL：阴影 38,999 ≈ 复现 39,013，receiver 未改**

## 3. 已排除清单

- producer 提交侧（2110 次写入实测）
- compare 方向、filters（双线性无 mip）
- stencil 翻译本身（front/back 4:95:95:0 解码正确）
- aux 尺寸错位（见 §4，修后仍无影）
- sampler border（见 §4，修后仍无影）
- 通道映射 / writeMask BGR 交换（因子写 B、D2 读 B 一致；
  **不要改 g3Blend writeMask 公式**，通用代码且与阴影无关）
- attr0 插值（noperspective 嫌疑排除：attr.z/w 是 x/y 线性函数，
  透视插值不扭曲；debug PS 实测梯度正常）
- blend 公式（Min(src,dst)，不丢弃）
- 常量缓冲基址/后半段（c24 后全零，base=0 实测）

## 4. 附带 bug（真实存在，实验已修，未进 main）

1. **Aux 错位 +2 word**：receiver PS 读 word36 做 slot1 尺寸除数，
   宿主公式 `32+base+buffers+index`（`BindingPlan.h:13`）写到 word34。
   差值 = 起始常数 32 vs 33 + constant alias 多占一个 unified 编号。
   D2 变体同一布局（读 word31/32/38），与历史提交 `6eca0b1` 的
   AUX 31/32 补丁吻合。shader 有零值回退到物理尺寸（2048²），
   推测无害；实验补写 words[35/36] 后 `aux_slot1=08000800` 生效但仍无影。
   通用修复方向：`33+base+buffers+alias数+index`，需评估无 alias shader
   的 +1 偏差与 D2 补丁交互。
2. **Sampler border 硬映射**：guest 描述符 clamp=ClampBorder、border=White
   （d[3]=0x80000000），宿主 `materialSampler` 硬映射 ClampToZero 且不读 s[3]。
   实验改 ClampToBorderColor+OpaqueWhite 后仍无影。修复本身正确，
   防图集外误影，不决定图集内投影。

两者值得进 main，但**不能宣称修阴影**。

## 5. 真机未修复的可能原因（排序）与下一步验证

### 可能原因

1. **exp 包增量链接未真正含修复（优先排查）**：打包只重编了 `Screen.m.o`，
   增量链接 a987175 产物。`DrawState.h` 的 `g3ApplyDraw` 若被其他 .o 内联
   （Geometry.inc 等包含方），那些 .o 没重编则修复不在包内或只部分生效。
2. **iOS 540p 路径差异**：真机可能走 Game540 / 不同 shader 变体 /
   不同 receiver，Mac 实验宿主是 1280×720 原生路径。540p 还有独立的
   Build 29 `depth-registration-invalid` 问题（见原交接），与阴影分开。
3. **Stencil 冲突情形**：compare≠Always + Replace + TESTVAL≠OPVAL 时
   fallback 保留 TESTVAL（比较对、写入错）。真机场景若大量命中冲突，
   阴影仍缺。census 日志 `stencil-replace-conflict` 可证。
4. **D2 消费者 iOS swizzle 差异**：Mac 上因子写 B、D2 读 B 一致；
   iOS 变体若 swizzle 不同，mask 有影也显示不出来。
5. **观察场景/机位差异**：Gary 观察位置可能不在首战盖亚接触投影区，
   或阴影很淡被忽略。需同机位截图确认。

### 下一步验证步骤（按序）

1. 确认包内二进制含 OPVAL 逻辑：反汇编 exp 包主二进制 `g3ApplyDraw`
   相关代码，或查字符串 `stencil-replace-conflict` 是否存在；
   不存在/逻辑缺失 → 全量重编（所有包含 DrawState.h 的 .o）重新打包 A/B。
2. 真机抓日志：开诊断，同场景记录 `stencil-replace-conflict` 计数、
   receiver/mask 相关行，与 Mac 实验数值对照。
3. 540p 与 720p（原生宽高比）各测一轮，确认是否路径差异；
   记录 Gary 观察的场景、机位、分辨率。
4. 若包内修复确认存在且日志无冲突：查 iOS receiver 变体与 D2 swizzle，
   在 iOS 路径复现 mask 统计（或 Mac 宿主切 540p 配置复现）。
5. 视觉验收：同机位同动作前后截图，投影随动作/移动变化才算修复。

## 6. 实验资产位置

- 实验宿主：`/Volumes/Example/GOW3/_build/gaia-producer-evidence-offline/`
  （环形记录、debug PS、aux/border 修复、mask 四通道统计 `gaia-mask4`、
  备份 `Geometry.inc.pre-debugps.bak` 等；A/B hack 开关在
  `Geometry.inc` / `GaiaShadowBenchRead.inc`）
- 确定性进世界 driver：同目录 `drive-blind.py`（pad.txt 盲按键，
  frame 350 CIRCLE 跳片头 → DOWN+CIRCLE 选 LOAD，
  以 `AIR_GAIA_CHECKPOINT` 为成功判据；菜单到达不再靠图像检测）
- 各轮输出：`/Volumes/Example/GOW3/_build/capture43-gaia-headless-native-shadow-receiver-*/`
  （producer 第 1–25 轮、witness、auxfix、stats、borderblack、comparenever、
  stencilalways、debugps、attr、limit、maskclear、stencil、gequal、
  stencillog、opval 等，play.log 含关键日志行）
- 反汇编与 patch 脚本：Muse VM `$LOCAL_DIAGNOSTICS/`
  （receiver PS/VS AIR、patch_*.py、本交接副本）
- 原交接：`$LOCAL_HANDOFF/GOW3-______-2026-12-26.md`
  （D2 AUX 31/32 修复、Build 29 540p depth 错误、Vulkan 参考状态）
- iOS 包目录：`/Volumes/Example/GOW3/iOS/68bb087-exp-shadow-build28-21c732/`
  （含 PACKAGE-RECEIPT.json，标 EXPERIMENT）

## 7. 约束与验收标准

- Mac 实验、iOS 发布候选、资产分开；阴影修复确认前不进 main
  （Gary 指示先放实验分支）。
- 实验约束：不额外 Store、不拆 pass、不全量读回、不加 GPU 等待；
  texel 检查用既有同步点受限对比，不用强制拆 pass 冒充自然帧。
- 不跑 Vulkan 参考（内存保护线：需 7104 MiB + 2 GiB headroom，
  不绕过、不关 Gary 程序）；Metal 路线优先。
- 签名：SSH 内 codesign 因登录钥匙串锁定失败，Gary 在 GUI 终端跑
  `$LOCAL_SIGN_SCRIPT`（快）；避免 GOW3 `sign_play.py`
  全量重审计。pgyer 上传从 Mac 用 nvm Node PATH，公开安装无密码。
- 改完代码拉到 Mac 本地（Gary 要求 always）；打包回复注明 6 位 commit。
- **验收**：同机位、同动作、同配置前后原始截图，角色投影随动作/光照
  明显变化；证据链 角色写入 → 地面读取 → 最终呈现闭环；
  Mac live-host、iOS 540p 真机、未验证范围分开报告。
  参数验证、mask 像素数、包上传都不算阴影修复交付。
- Build 29 540p `depth-registration-invalid` 是独立问题，
  不要归因于阴影/AUX 修复，不要靠删 Store/跳检查/关 alias invalidation 绕过。

## 8. 未验证项汇总

- iOS 真机阴影视觉验收（exp 包反馈未修复，原因待 §5 排查）
- exp 包二进制是否完整含 OPVAL 修复（增量链接嫌疑）
- stencil 冲突情形真实发生率（census 未抓）
- aux/border 通用修复的影响面（未进 main）
- 音频 QoS 修复量化（filler 占比新日志未抓）
