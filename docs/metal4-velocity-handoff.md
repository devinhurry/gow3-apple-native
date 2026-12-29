# Metal 4 首战 1× 换机交接

2026-12-30 · `main` · CUSA01740 01.00 · Mac 原生 ARM64 回放

**M2 mini 固定 720p 首战平均 115.96 FPS，后半段仍差约 0.65 ms/帧。** `4c9ee7a` 四轮独立热跑 115.02、116.35、115.35 和 117.14 FPS。合计 2,880 次真实新绘制，按总时间计算前半段 120.97，后半段 111.34。四轮 1% low 为 59.80–66.64 FPS。末帧均可见首战敌群。保留运动矢量、全部绘制、纹理、查询、谓词和读回，0 插帧，无物理显示反馈。iPhoneOS ARM64 Play 已编译链接，未在真机运行。参见[主线账本](main-fps-ledger.md#renderer-control-m2-20261230)。

**下一轮用 NEW 作对照。** 保留本次主线的绑定计划缓存、[S1 图形包](#固定-720p-重编与后段复测)和 [H 的来宾 CPU 训练记录](#训练并复测来宾-cpu-优化)，使用 `--late-combat`。普通分批门槛 64，忙时提前提交 224，长通道拆分 128，最多两次。S1 和训练记录均为可选项。H 的[上一轮对照](metal4-battle-ab.md#producer-m2-20261230)改善了提交线程 CPU 和完成间隔。本轮[交替复核绑定缓存](metal4-battle-ab.md#raylate-m2-20261230)，PM4 线程每笔节省 0.138 ms，完成间隔差 −0.017 ms，95% 区间 −0.095 至 +0.061。各轮工作量不同，未确认缓存带来整帧提速。

**后半段平均每帧 8.981 ms，目标 8.333 ms。** GPU 覆盖 7.573 ms，空档 1.406 ms，其中开始提交到 GPU 开始为 0.786 ms。CPU 与 GPU 可重叠。[分解提交时序](metal4-battle-ab.md#queue-lead-m2-20261230)的 LEAD 对照侧后半段，调用和信号入队合计只占约 0.020 ms 空档。全局或只在主场景调整提前提交都没有稳定收益。保留现有门槛。另一次按直接写入者检查 720 帧，没有命中[光束遮罩](metal-ray-mask.md)。 单独[训练渲染器](metal4-battle-ab.md#renderer-profile-m2-20261230)的两轮为 114.68 和 119.51 FPS，绘制量不同，未启用。

**[运动矢量分阶段实验](metal4-battle-ab.md#motion-stage-m2-20261230)已完成。** 后半段顶点均值 0.723 ms，片元 0.042 ms。重复的四个骨骼地址已经被编译器合并。额外合并边界检查让顶点平均少 0.024 ms，整帧差 +0.003 ms。提前提交可见性查询也没有稳定的整帧改善。S1 和批次策略保持原样。

**[首次忙等的计数器已确认](metal4-battle-ab.md#motion-task-m2-20261230)。** 后半段的另一处睡眠轮询在等两笔之前的 GPU 标签，其中 GPU 结束后只剩约 0.080 ms。保留完成条件。每笔八次忙等中，第一次返回位置为 `1b0104`，占约 0.94 ms。两轮共 1,440 笔确认，每笔所跟踪的六个工作中，最后递减到零的计数器与主线程第一次等待的地址一致。只在 `1fce00` 临时提高优先级，忙等少 0.226 ms，整帧多 0.079 ms。保留三个 utility 线程。

**[最后归零的任务](metal4-battle-ab.md#六个任务在哪一步拖住主线程)在入队后很快开始。** 用原优先级实测 719 笔作业，主线程平均等 0.978 ms，只有 0.005 ms 与该任务排队重叠。工作回调开始到进入 `1fba90` 的这段重叠 0.553 ms，函数内重叠 0.417 ms。后半段有 313/359 笔是第 4 或第 5 个任务最后归零。强制内联 `1fb750` 没有加快整帧。

**下一步先查第 4 和第 5 个任务在进入 `1fba90` 之前做了哪些计算。** 保留 NEW、S1、H 和 `--late-combat`。上述诊断用的是 `f981b2b`，本机 `_build/motion-1230-f981b2b/` 下有 `queuepath.py`、`chain.py` 和逐笔记录。主线后续加入的[首战固定帧回放](metal-ray-mask.md#首战固定帧回放)可单独核验图形改动，不能替代来宾 CPU 的输入和写回对照。

1. 按队列槽位和计数器配对，沿 `1a5710`、`1ae4d0`、`1ffb20` 至 `1fce00` 记录嵌套调用。先找哪个函数同时占用较多线程 CPU、又和主线程等待重叠。若长时间主要出现在没占用 CPU 的时候，停止该函数的代码改写。
2. 若有集中的计算热点，用相同输入逐位比对寄存器和内存写回，再在同一进程交替运行并按相反顺序复核。以提交完成间隔、GPU 空档和最慢 8 笔为准。忙等缩短但整帧没有变快时，保留原路径。

**不要用旧窗口判定首战达到 120 FPS。** 固定 720p、1×、保留运动矢量的短窗口曾得到 138.655 和 132.018 FPS，但两次末帧都在开场对白。按帧号发出的输入得到了确认，游戏进度仍有差异。现在用 `--late-combat` 在原锚点 +2100 开始取完整 720 次输出，单独核对末帧、工作量和最慢区间。参见[重编与实测](metal4-battle-ab.md#retune-m2-20261230)和[主线账本](main-fps-ledger.md#retune-m2-20261230)。

**运动矢量 B 继续只用于诊断。** 两轮 A 对 A 固定步长对照的最后 720 张输出没有任何相同的完整摘要，绘制序列也不同。继续验证 B 需要同一帧的输入快照。不能把相同的手柄记录当成相同的 GPU 输入。

## 前一轮运动矢量实验

**换机 A/B 已完成。下一步用相同的绘制序列核验画面和读回。** M2 mini 的两轮独立进程对照及两轮交替实验确认，动态模糊关闭时从源头进入空列表出口，可以消除两种运动矢量绘制。配对测得 GPU 完成间隔平均缩短 0.499 ms，实验组仍为 8.742 ms，超过 120 FPS 的 8.333 ms。B 只用于诊断。参见[实验与验证缺口](metal4-battle-ab.md#velocity-m2-20261230)和[主线成绩](main-fps-ledger.md#velocity-m2-20261230)。

1. 固定同一帧的实际命令、绑定、初始附件内容和可见性状态，先在两次独立运行中验证 A 对 A 可重复。避免在同一提交里反复编码整帧。无法对齐输入或复现对照时，停止等价性判断。
2. 在副本上对照 A/B 的最终颜色、后续依赖的深度和模板、查询、谓词、CPU 可见读回及跨帧读取。运动矢量附件本身预期会改变，必须追到其所有使用方。任一外部可见差异都否决当前开关。保留快速转镜、翻滚、透明物体、过场、暂停和重新打开动态模糊的检查。
3. 将固定尺寸与动态档位分开报告。主线仅在明确开启动态分辨率、选择 80 或 120 FPS 且可变步长生效时调整升降档门槛。实测动态 120 档首战降至 360p，约 118 FPS。固定 432p 不限帧的两轮平均超过 120，固定 720p 未达到目标。

## 上一台机器的记录（2026-12-29）

- 实测源码基线 `3ff689eb4f9fc1d3880e10f8434a44362683e1a2`。M2 Air 上 720p 主场景带深度的 sRGB 通道平均累计 4.515 ms。运动矢量材质开头的通道约 400 次绘制，累计 1.300 ms/作业。通道时间可重叠。
- 关闭动态模糊时仍产生运动矢量。追踪颜色、深度以及子视图后，72 个采样窗口里未发现这两张 640×360 纹理被采样。跨帧复用、CPU 读回和别名还没排除。
- A 是当前主线。B 在 AOT 阶段校验 `f_175100` 整个函数的摘要，在原来的列表数量判断处，动态模糊关闭时进入已有的空列表出口 `L_175557`。保留清理逻辑。不要在 Metal 层按着色器 ID 丢弃绘制。B 只用于测试，不能发布。
- [当时的实验](metal4-battle-ab.md#frag1x-20261229)在外置盘断开时中断。恢复后同进程切换实验在首战前停止。换机脚本改用两份独立进程，避免依赖本机私有插桩和缓存。两份源码已经用真实输入核验，B 版对应翻译单元通过 iPhoneOS ARM64 编译。
- CPU 表面布局复用另测得进程 CPU 能耗每作业下降 3.75%，默认关闭。先不要在这轮 A/B 打开。旧片元法线实验曾两次 GPU 挂起，勿复用它的多次编码方案。

## 本机准备

在新的 Apple Silicon Mac 上拉取 `main`，记录实际提交。按 [Play 构建说明](../packaging/ios/PLAY.md) 准备 Xcode、Python 3.12、Host 依赖与自己的配对资源。请在仓库外的本机配置中设好以下绝对路径。克隆仓库不会带上游戏、图形包、用户数据或预热缓存。

| 变量 | 内容 |
|---|---|
| `GAME` | 已挂载、核验过卷 UUID、可写且有足够余量的游戏根目录 |
| `RES` | Mac 应用的 Contents/Resources，含 build-manifest.json 和 Recompiler |
| `PROFILE` | 与 RES 配套的 1280x720-60 profile，含 boot-linked.bin、analysis.json、profile.json |
| `TN`、`DEPS` | TouchNX 源码根目录和已用 play_deps.py --host 准备好的依赖根目录 |
| `ROM` | 完整 romfs.img，本机 49,497,814,400 字节 |
| `SHADERS` | 配套 shaders.img，本机 SHA-256 为 `45c22d661ddd58e98fbd97d46c712852fcd6f4556d40d97a9b75c30942fe6542` |
| `BUNDLE` | 同版 Play 包的 Game 目录，含 Pair.plist、pso_manifest.tsv、boot-linked.bin、content.bin、patches.bin |

使用自己的同版配对包时记录不同的摘要，分别建立 A/B 对照。旧包缺少当前辅助布局等配对字段时，核验同版三份启动文件和图形包，再用当前 Play 打包流程重建实验用清单。保留原包，禁止放宽校验。以下命令在仓库根目录的同一个 zsh 会话按段执行。先核验挂载点，不能自动创建缺失的挂载点。使用新实验目录，两个程序共享构建输入和 PSO 缓存。构建脚本会将各自的 play-test、链接图和图形收据移入同卷 A、B 子目录。

```zsh
set -eu
umask 077
git status -sb
git rev-parse HEAD
diskutil info "$(df -P "${GAME:?}" | tail -1 | awk '{print $1}')" | grep 'Volume UUID'
df -h "$GAME"
test -w "$GAME/_build/experiments"
test -f "${BUNDLE:?}/Pair.plist"
cmp "${PROFILE:?}/boot-linked.bin" "$BUNDLE/boot-linked.bin"
stat -f '%z' "${ROM:?}"
shasum -a 256 "${SHADERS:?}" "$BUNDLE/Pair.plist"
```

```zsh
EXP="$GAME/_build/experiments/velocity-$(date +%Y%m%d-%H%M%S)"
mkdir "$EXP" "$EXP/tmp"
export TMPDIR="$EXP/tmp" PYTHONDONTWRITEBYTECODE=1
unset G3_AOT_PROFILE G3_AOT_SURFACE_CACHE G3_AOT_HALF_PARTICLES G3_AOT_WAD_BUDGET G3_IOS_FIRST_BATTLE_BUILD
{ date; git rev-parse HEAD; stat -f '%d:%i %N' "$EXP"; echo "pid=$$ velocity AB running, remove scratch on success, interrupted 48h"; } > "$EXP/status"
W="$EXP/_ios-arm64-build"
python3.12 -B tests/mac_velocity.py build --work "$W" --resources "${RES:?}" \
  --profile "$PROFILE" --touchnx "${TN:?}" --deps "${DEPS:?}" --shaders "$SHADERS" \
  --jobs 4 > "$EXP/build.log" 2>&1
cat "$W/velocity.json"
```

本次 A / B 的 `unit` 摘要前缀为 `b4bbd9dd2295` / `a42edcb8f125`。不同主线可能影响源码。遇到未校验的函数、配置或图形包直接检查输入，不要放宽摘要校验。

## 固定 720p 重编与后段复测

按上面的准备步骤核验本机外置卷和输入。另设 `CACHE` 为自己的 SPIR-V 目录，`BUNDLE` 必须包含当前 Play 生成并与原图形包配对的预热清单。使用新的实验目录，下面的构建不需要先编译 B。工作目录与 profile 要在同一卷，三份启动文件用硬链接。保持原始文件只读。图形包、采集和测试存档只留在本机。

```zsh
set -eu
umask 077
EXP="$GAME/_build/experiments/retune-$(date +%Y%m%d-%H%M%S)"
mkdir "$EXP" "$EXP/tmp" "$EXP/home"
mkdir -p "$EXP/home/Library/Caches"
export TMPDIR="$EXP/tmp" PYTHONDONTWRITEBYTECODE=1
unset G3_AOT_PROFILE G3_AOT_SURFACE_CACHE G3_AOT_HALF_PARTICLES G3_AOT_WAD_BUDGET G3_IOS_FIRST_BATTLE_BUILD
{ date; git rev-parse HEAD; stat -f '%d:%i %N' "$EXP"; echo "pid=$$ retune 1x running, clean on success, interrupted 48h"; } > "$EXP/status"

W="$EXP/_ios-arm64-build"
R="$EXP/variant"
HOME="$EXP/home" G3_OFFLINE_TUNE=alpha,focus,lighting,offsets,packed_lights,rigid_depth,saturated_lights,skinning,volume \
  python3.12 -B tests/mac_retune.py --image "$SHADERS" --bundle "$BUNDLE" \
  --cache "${CACHE:?}" --profile "$PROFILE" --touchnx "$TN" --out "$R"
python3.12 -B tests/mac_velocity.py build --control-only --work "$W" \
  --resources "$RES" --profile "$PROFILE" --touchnx "$TN" --deps "$DEPS" \
  --shaders "$R/shaders.img" --jobs 4 > "$EXP/build.log" 2>&1
```

上面命令构建 S1。复现 T1 时仅去掉 `saturated_lights`，从同一原配对包开始，输出到新的实验目录。两包各自采集和配对，不能互换清单。

先看 `variant/tuning.json`。本机按 SPIR-V 内容摘要匹配后，基础库改动 5 项，补充库改动 62 项，缺失 6 项保留原程序。已改动程序的原始编译、链接结果必须能复现旧 AIR。所有其他程序要核验最终指令。工具只归一化编译器版本和匿名类型编号。改写后的程序仍需实测画面和读回。不要把此图形包作为正式版发布。

```zsh
run_late_case() {
  local folder="$1" run="$2"
  shift 2
  python3.12 -B tests/mac_velocity.py run --work "$W" --arm A --rom "$ROM" \
    --shaders "$R/shaders.img" --bundle "$folder" --run-dir "$EXP/$run" \
    --late-combat "$@" > "$EXP/$run.out" 2>&1
}
run_late_case "$R/Game" first --capture-pso
HOME="$EXP/home" python3.12 -B tests/mac_retune.py --pair-only \
  --image "$R/shaders.img" --bundle "$R/Game" --cache "$CACHE" \
  --profile "$PROFILE" --touchnx "$TN" --out "$EXP/paired" \
  --capture "$EXP/first/pso_seed_capture.tsv"
run_late_case "$EXP/paired/Game" repeat
run_late_case "$EXP/paired/Game" batch --batch-query-post
```

只接受本轮新写入且完整图形包编号匹配的采集。可重复给出 `--capture` 合并多次同包实采。同一图形包用 `--pair-only` 时会保留通过配对校验的旧清单行，合并后再核对导出和阶段。重编图形包时重新采集。第二阶段重新生成 Game 目录，复用原图形包。上面三轮共用缓存，后两轮不能说明全新缓存的预热效果。每轮分别看 `run_ok`、`raw_720`、76 次相对输入确认及末帧。报告真实新绘制、像素变化、Metal 输出与 1% low，禁止用开场或插帧数代替实战成绩。

## 训练并复测来宾 CPU 优化

从上节已配对的 S1 继续，沿用已核验的同卷实验目录和 `run_late_case`。训练只在 Mac 跑，优化版可在两端编译。下面两次构建各用新的工作目录，共享同一份游戏和图形包。它们的项目管线缓存各自独立，分别统计冷跑和热跑。用同一路径重建时仍需记录实际程序摘要。

```zsh
(
  unset G3_AOT_PROFILE
  W="$EXP/train/_ios-arm64-build"
  mkdir "$EXP/train" "$EXP/pgo"
  python3.12 -B tests/mac_velocity.py build --train-aot --control-only --work "$W" \
    --resources "$RES" --profile "$PROFILE" --touchnx "$TN" --deps "$DEPS" \
    --shaders "$R/shaders.img" --jobs 4 > "$EXP/train/build.log" 2>&1
  run_late_case "$EXP/paired/Game" counters
)
```

检查 `counters/summary.json` 的输入确认、绘制量和末帧。收集计数会明显减慢游戏。若训练结束时已进入死亡菜单，可用同一训练程序在新目录去掉 `--late-combat` 重采。实测这次短训练仍在交战。下例第二段使用原目录，重采时把 `counters` 换成实际选中的目录。最终优化版和对照版测速都保留 `--late-combat`。

```zsh
(
  export G3_AOT_PROFILE="$EXP/counters/guest.profdata"
  test -s "$G3_AOT_PROFILE"
  test -s "${G3_AOT_PROFILE}.json"
  W="$EXP/pgo/_ios-arm64-build"
  python3.12 -B tests/mac_velocity.py build --control-only --work "$W" \
    --resources "$RES" --profile "$PROFILE" --touchnx "$TN" --deps "$DEPS" \
    --shaders "$R/shaders.img" --jobs 4 > "$EXP/pgo/build.log" 2>&1
  unset G3_AOT_PROFILE
  run_late_case "$EXP/paired/Game" pgo-cold
  run_late_case "$EXP/paired/Game" pgo-warm
)
```

只把 `pgo-cold` 和 `pgo-warm` 用于独立优化版验证。训练轮开销很高。保留 `guest.profdata` 和同目录的 `guest.profdata.json` 供后续本机构建，详情见 [Play 的编译设置](../packaging/ios/PLAY.md#optional-guest-cpu-profile)。下面的运动矢量对照另用最初包含 A 和 B 的工作目录。

## 对照顺序

```zsh
run_velocity_case() {
  python3.12 -B tests/mac_velocity.py run --work "$W" --arm "$1" \
    --rom "$ROM" --bundle "$BUNDLE" --shaders "$SHADERS" \
    --run-dir "$EXP/$2" --gpu-every "$3" "${@:4}" > "$EXP/$2.out" 2>&1
}
run_velocity_case A probeA 13
run_velocity_case B probeB 13
```

先查两组的 `play.log`、`summary.json` 和末帧截图。确认 `msaa=1`、`motion_blur=0`、1280×720 固定、无插帧、读回正常。核对 `[gnm-program]` 中的 `d0b03eebc03ffde3`、`d5294e78f998dd83`，检查实测总绘制数和通道耗时，不能只看通道首个程序。若两组都没有这类工作，先查版本、场景和生产函数命中。若有画面、查询、读回错误，停止性能对照，保留失败日志。

```zsh
run_velocity_case A a1 0
run_velocity_case B b1 0
run_velocity_case B b2 0
run_velocity_case A a2 0
```

单独复测正式路径的帧率档位时只用 A。下列两轮分别测试动态 120 档和不限帧固定 432p，逻辑输出仍为 1280×720。核对 `Metal 4 scene` 切换日志和 `summary.json` 的 `run_note`。不要把这两轮放进上面的运动矢量 A/B。

```zsh
run_velocity_case A adaptive120 0 --adaptive-fps 120
run_velocity_case A fixed432 0 --height 432
```

- 对每轮单独检查 `run_ok`、锚点、手柄确认、`raw_720`。窗口需有 720 次新绘制、720 次像素变化、720 次 Metal 输出、0 生成。对比 GPU 覆盖、GPU 空档、每帧绘制数、实际新绘制 FPS 与 1% low，保留冷、热和反序复测。脚本检测菜单后发输入，若菜单信号缺失应检查录像和日志。
- 这是实战输入对照，时序和镜头会变化。**仍需固定相同的绘制序列验证画面**。检查相机快速移动、翻滚、透明物体、过场、暂停和重新开启动态模糊。核对相同输入的颜色、深度、模板、查询与外部可见读回。不要用不同进度的末帧截图证明逐像素等价。
- 把结果和复现元数据写入 [实验记录](metal4-battle-ab.md)。实际测到主线 A 的 FPS 时另记 [主线账本](main-fps-ledger.md)。核验后把日志与简要结果保存到实验目录之外，按 AGENTS.md 清理本次临时输出。只提交不含游戏数据的代码和结论。
