# 主分支帧率台账

这是 `main` 有实测帧率的版本的固定登记处。测了就追加记录，没测的版本不补数字、不要求重跑。下列为能核实源码与产物的历史补录，不是所有旧跑次都已补齐。独立实验、失败复现和原始回放仍留在各自记录；只有原样进入 `main` 的实测源码才可带明确来源登记。后续文档提交不自动继承上一版帧率作为新测量。

每次至少登记：日期时间/时区、精确提交与二进制/配套版本、设备和已知 OS、游戏/场景/输入与锚点、实际分辨率/MSAA/补帧和相关开关、冷暖/缓存、帧率指标与样本数、是否配对和证据链接或相对路径。冷、暖、对照、复测各写一行。未知写「未记录」；不把普通冒烟测试写成匹配 A/B。资料只指向项目文档或本地证据相对路径，不提交游戏数据、原始日志、用户资料或凭据。

## 指标与共同条件

- **新绘制**：720 个 VideoOut 输出中的实际新绘制，每个注明通过像素变化验证；**像素变化**：单独统计的相邻不同画面窗口，表内为 660 个输出。两种采样范围可能不同，不可互换。
- **Guest flip** 是客体输出事件；**Host/Metal output** 是主机输出计数；**Drawable 回调**是有确认时间戳的显示反馈。它们都不能直接当作物理屏幕上的独特新绘制帧。`—` 表示未记录或不适用。
- 以下同为 Mac mini M2 原生 Metal 4、CUSA01740，1280×720、2× MSAA、无补帧。各轮 OS 版本未单独核实。未特别注明的首战均用完整镜像（49,497,814,400 B）、启用片头影片流程；开场镜像为 510,268,672 B。「split」为生效的长通道拆分值，不能用 `cut` 或启动器值代替。没有单独冷暖证据的记录不推测缓存温度。

## 历史补录 · 2026-12-24（北京时间）

`渲染/像素/回调` 单位均为次/秒，顺序依上文。除注明旧窗口或启动检查外，表中有新绘制值的记录均为 720 个新绘制且像素变化、0 生成帧。二进制标识为 SHA-256 前缀。除同一程序的 split 控制明确标注外，以下不作严格配对性能结论。

| 启动时间 | 实测源码 / 二进制（SHA 前缀） | 首战锚点 · 实际模式 · 场景 / 缓存 | 新绘制 / 像素变化 / Drawable 回调 | GPU ms/输出 · p95 ms | 本地证据 |
| --- | --- | --- | --- | --- | --- |
| 01:36:32 | `902c134` / `6888c2894ae4` | 3101 · legacy · split 仅有启动器 64 报告 · 旧窗口 | — / 56.405 / 30 | 16.390 · — | E1 |
| 01:59:33 | `f522eff` / `c19f32f74ac5` | 3101 · legacy · split 256 · 单轮对照 | 49.801 / 49.916 / 30 | 16.635 · 23.645 | E2 `battle-f522eff-legacy` |
| 02:00:54 | `f522eff` / 同二进制 | 3101 · exact-color · split 256 · 单轮对照 | 55.319 / 55.462 / 30 | 14.493 · 22.901 | E2 `battle-f522eff-exact-color` |
| 02:02:13 | `f522eff` / 同二进制 | 3101 · adaptive · split 256 · 单轮对照 | 53.486 / 53.358 / 30 | 14.785 · 24.172 | E2 `battle-f522eff-adaptive` |
| 02:08:27 | `f522eff` / 同二进制 | 3101 · exact-color · 实际 split 256 · 旧版复测 1 | 55.773 / 56.065 / 30 | 14.548 · 22.388 | E3 `battle02-main` |
| 02:09:47 | `f522eff` / 同二进制 | 3101 · exact-color · 实际 split 256 · 旧版复测 2 | 56.778 / 56.940 / 30 | 14.214 · 21.731 | E3 `battle03-main` |
| 02:14:51 | `b76d4db` / `d8b105502fd7` | 3101 · exact-color · split 64 · 同二进制 ABBA 的 A1 | 58.768 / 58.659 / 30 | 14.546 · 20.459 | E3 `battle05-fixed` |
| 02:16:11 | `b76d4db` / 同二进制 | 3101 · exact-color · 显式强制 split 256 · B1 | 54.207 / 54.691 / 30 | 14.759 · 23.300 | E3 `battle06-control` |
| 02:17:31 | `b76d4db` / 同二进制 | 3101 · exact-color · 显式强制 split 256 · B2 | 56.924 / 57.185 / 30 | 14.403 · 21.375 | E3 `battle07-control` |
| 02:18:51 | `b76d4db` / 同二进制 | 3101 · exact-color · split 64 · A2 | 58.795 / 58.687 / 30 | 14.652 · 20.049 | E3 `battle08-fixed` |
| 02:20:09 | `b76d4db` / 同二进制 | 3101 · 当时主线默认 legacy · split 64 · 单轮 | 55.789 / 55.880 / 30 | 16.285 · 21.731 | E3 `battle09-fixed-legacy` |
| 02:45:26 | `b76d4db` / 同二进制 | 3101 · exact-color · split 64 · 独立基线复测 | 58.759 / 58.639 / 30 | 14.623 · 20.314 | E4 `baseline-replica-2` |
| 03:07:36 | `92cb905` / `43268b1652e1` | 3101 · 默认 legacy · split 64 · PS4 试验开关未设 | 55.691 / 56.144 / 30 | 16.365 · 21.610 | E5 `default-legacy-smoke` |
| 10:50:26 | `3dc5fc2` / `b38b8edcd951` | 3101 · 新默认 exact-color · split 64 · 默认冒烟 | 58.946 / 58.857 / 30 | 14.767 · 20.182 | E6 `default-exact-color-smoke` |
| 14:11:10 | `f4ffa0a` / `0d4cee10073c`（B18） | 3110 · exact-color · split 64 · 冷，启动 0 档案 · 2209.464 draws/output | 40.463 / 40.590 / 29.138 | 21.272 · 29.833 | E7 `merged-default-smoke` |
| 14:13:15 | `f4ffa0a` / 同二进制（B18） | 3101 · exact-color · split 64 · 暖，启动 12 档案 · 1942.755 draws/output | 58.401 / 58.296 / 30 | 14.775 · 21.148 | E7 `merged-warm-smoke` |
| 15:08:04 | `f1d56a1` / `c69badbeb738`（B19 试发版源码 · Mac 配对启动检查） | 非首战 · 720p/2× exact-color，split 64 · 启动 4 档案 · 结束于输出 660 | — / — / —；仅 Host frame 600：59.53/s；截至 flip 600 的 guest rate 59.6/s | — · — | E8 |
| 16:41:04 | `4f16e77` 发布回执关联 / `8ea53c9b0c99`（B20、图形指纹 `2c5209`） | 2166 · exact-color · split 64 · 发布配对冒烟；原实测的 Mac 二进制与 B20 阶段重链相同 | 54.340 / 54.149 / — | 15.327 · 23.308 | E9 |
| 18:34:12 | `1c3e69d` / `02778a66e8f9`（B20 `2c5209`） | 2814 · 开场镜像、启用片头流程、无 Options · exact-color/split 64 · 独立新 User | 55.307 / 55.130 / — | 14.629 · 22.106 | E10 `opening-reference` |
| 19:14:30 | `7674912` / `d18a9084737a`（B20 `2c5209`） | 2713 · 开场镜像、未启用片头流程、无 Options · exact-color/split 64 · 独立新 User | 56.374 / 56.546 / — | 14.868 · 22.281 | E10 `geometry/baseline-final` |

`3dc5fc2` 的后续 `31388ea` 只补文档；不另计一轮。`1c3e69d` 与 `7674912` 为本地实测后原样快进进入 `main`。B20 行由发布配对回执与同一 Mac SHA 建立产物关联，不把发布提交时间当测量时间。B18 冷暖虽同一二进制，锚点和绘制量不同；B18、B20 和开场镜像实验也不是严格同输入，不据此推断单一提交造成回归。较早的纹理原型和着色器视图实验的帧数不计为主线生产基线。

## 证据索引

下列 `Builds/` 指 Mini 保留的 CUSA01740 构建归档根；`Handoff/` 指 NAS 交接根。实景回执一般为该目录的 `summary.json` 和相邻 `play.log`；它们未提交到仓库。

| 编号 | 路径与验证说明 |
| --- | --- |
| E1 | `Builds/shared-core-checkpoint-02-03/mac-gameplay`；同级 `source.commit`。参见[共享核心验证](metal4-shared-core-ledger.md)。 |
| E2 | `Builds/mac-full/integration-0cb09bd-20261224-0137`；[纹理模式实测及实际 split 更正](mac-metal4-texture-usage.md#first-battle-on-the-shared-core-2026-12-24)。 |
| E3 | `Builds/mac-full/mac-core-check-20261224-0206`；[有效长通道阈值、ABBA 及限制](mac-metal4-texture-usage.md#m2-pass-split-retest)。 |
| E4 | `Builds/mac-full/ps4-native-five-gaps-20261224`；[参考二进制及独立实验](mac-metal4-ps4-native-five-gaps.md#mini-真机结果)。 |
| E5 | `Builds/mac-full/ps4-native-main-integration-20261224`；`Handoff/ps4-native-main-integration-20261224/default-smoke-summary.json` 与 `source.commit`。 |
| E6 | `Builds/mac-full/mac-exact-color-default-20261224`；`Handoff/mac-exact-color-default-20261224/default-smoke-summary.json` 与 `linked-source.commit`。 |
| E7 | `Builds/strict-main-release-20261224`；`Handoff/strict-main-release-20261224/RELEASE.md` 及构建、冷暖回执。 |
| E8 | `Builds/main-f1d56a1-release-gate-20261224/runtime-matched.log` 及同级 `source.commit`。只核验配对启动，不能拿它补 B19 首战。 |
| E9 | `Builds/embedded-20261224-1608/final/battle-final` 与同级 `rebuild.log`；`Handoff/GOW3-CUSA01740-B20-2c5209/evidence/mac-first-battle.json` 及 `验收.md`。不是此前 16:25 的本地 embedded Play19 候选，也不是 iPhone 验收。 |
| E10 | `Builds/gnm-stop-b20-20261224`；`Handoff/gnm-pause-metal4-20261224/RESULT.md` 及 `pause-receipt.json`。含 Options 功能回放，但包含菜单的混合窗口不算普通首战成绩。 |
| E11 | `Builds/main-fps-recheck-20261224`；逐轮 `summary.json` 和 `play.log`、`analysis.json`、`RESULT.md`、隔离预热和窗口条件。 |

## 完整镜像暖档复测 · 2026-12-24（北京时间）

Mac mini M2 / macOS 27.2（26B123），完整 CUSA01740、片头影片流程、1280×720、2× MSAA、exact-color、split 64、普通 Recorder、无补帧，窗口报告 60 Hz。五轮均 720/720 新绘制且像素变化、0 生成帧。B20 两个源使用同一 `2c5209` 配对，并在独立缓存中从同一预热档案种子启动，每轮实际加载 11 个档案。B18 从其同版旧图形包和暖档副本启动（12 个档案）；未混用着色器库。启动 PSO 与 TSV 预热开启；B20 战斗内仍有未命中和管线用时，不能说零新增编译。窗口不是物理新帧的验收。

| 启动时间 | 源码 · 措施 · 锚点 | 新绘制 / 像素变化 / Drawable 回调 | GPU ms/输出 · GNM CPU ms/job · p95 ms | Draws/输出 · 校验 ms/输出 | E11 目录 |
| --- | --- | --- | --- | --- | --- |
| 19:31:00 | `7674912` · 暖 A1 · 3102 | 58.165 / 58.206 / 58.144 | 15.079 · 11.275 · 20.397 | 1912.527 · 0.152 | `warm-latest-a1` |
| 19:32:19 | `4f16e77` 发布回执所配 Mac 程序 · 暖 B1 · 3101 | 57.809 / 57.877 / 57.889 | 15.088 · 11.581 · 20.807 | 1960.418 · 0.142 | `warm-b20-b1` |
| 19:33:37 | `7674912` · 暖 A2 · 3101 | 58.265 / 58.250 / 58.230 | 15.075 · 11.287 · 20.123 | 1902.882 · 0.151 | `warm-latest-a2` |
| 19:34:56 | `f4ffa0a` · B18 自己的暖档 · 3101 | 58.919 / 58.818 / 58.750 | 14.724 · 10.469 · 19.475 | 1921.264 · 0.140 | `warm-b18-historical` |
| 19:36:16 | `7674912` · 暖、仅强制基准普通 VideoOut 纹理 / `getBytes` · 3101 | 57.689 / 57.645 / 57.719 | 15.215 · 11.784 · 20.574 | 1983.600 · 1.066 | `warm-latest-readback-control` |

- 最新两次普通暖档均约 58 FPS，旧 B20 同包重测 57.809 FPS。A/B/A 战斗输入相对锚点最多差 1 输出；按相对窗口偏移差 ≤2、draw 数差 ≤2% 的 60 输出窗筛查，正反两对分别有 7、5 窗，GPU 差中位（B20−最新）为 −0.020、−0.050 ms。这不是同画面、同指令的逐帧匹配，不能声称微小提速，也没有看到暂停修复导致掉到 56。
- 原先 56.374 来自开场镜像、离屏 `getBytes`（校验 1.336 ms/输出）；相同最新程序的完整镜像窗口暖档使用共享缓冲，约 0.15 ms/输出。同窗强制普通纹理时校验变为 1.066 ms/输出、58.265→57.689，说明测试读回会降低读数。强制轮的 draw 数仍多 4.2%，不能将全部差异归给读回。跨 B18／B20 的暖档残差只约 0.7 FPS；GPU 多约 0.35 ms/输出，GNM CPU 多约 0.81 ms/job，等待反而较短。包、PSO 和实际负载不同，不能归因到某个提交。
- 首轮冷预热在 flip 3331 命中已有先例的 BGRA 深度附件兼容检查，未完成统计窗口，**无帧率结果**。有效轮 p95 约 19.5–20.8 ms，不能宣称稳定真实 60。实测 `7674912` 渲染器在起跑时的 `main` 为仅文档更新的 `c36c685`，未为文档重编产品。
