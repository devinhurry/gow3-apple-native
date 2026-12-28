# CUSA01740 on iOS 26

The iPhone app and Mac test run the same statically recompiled ARM64 game.
The graphics path goes from GNM calls through PM4 packets to native
[Metal 4](https://developer.apple.com/documentation/metal/understanding-the-metal-4-core-api)
render and compute encoders. The video decoder supplies image planes to this
path. VideoOut presents the completed game frame. Optional optical-flow frame generation runs after VideoOut and defaults to off.

The renderer reads live registers and guest memory. It resolves shader
variants using the vertex format, binds resources using Metal 4 argument
tables and uses residency sets to keep them alive until GPU completion.
A guest event or CPU readback waits for completion. On a missing or
incompatible indexed draw program the Play renderer can translate the
current GNM vertex or fragment stage and compile it through MTL4Compiler.
The first draw may stall. [Shader coverage](SHADER_COVERAGE.md) describes
which bindings qualify and how to precompile more of them. Unsupported
packets, programs or bindings still stop with a diagnostic. The mobile
build audits the linker inputs, symbols, dependencies and Metal selectors.
There is no Vulkan, MoltenVK or CPU JIT in this profile. The original
desktop application retains its separate renderer.

## Run on a registered device

Use iOS 26 or later with Metal 4 and BC texture support. Install the signed
IPA for your device. Keep the game volume and the matching `shaders.img`
outside the IPA. Tap the game image or graphics package in the bottom row to
select files, or copy both into the app’s Files folder.
When several game volumes are present, select one from the menu. Restart the
app to switch packs. Use local files for random access during play.

Use the graphics image beside the IPA. Its suggested name is
`shaders-<six digit fingerprint>.img`; `shaders.img` remains available for
existing tools. The name is optional. In the Files app, any top-level
`.img` in the game's Documents folder can be discovered by content.
The picker also accepts a valid graphics package with another extension.
An explicitly selected, compatible package takes priority; otherwise a
compatible Documents file is chosen in stable filename order. Earlier packs
can have the same six-digit number: Play still checks the complete expected
image SHA-256 and index plus the library and native payload hashes. Do not
delete old images if you keep previous IPAs.

| Game image | How the app reads it |
| --- | --- |
| Full `romfs.img` | Direct reads from `romfs/` |
| Compact `romfs.img` | On-demand reads through `g3/lzfse.index` |
| Opening `rom-part.img` | Direct or compressed reads, with a separate save folder for packs containing the executable or module directory |

You may rename game images to any unique `.img` filename.
You can repack assets, including a changed region file, without rebuilding
the app. The reader checks the container layout, bounds, readable startup
file and compressed block integrity. It does not compare game data with a
packaging-time fingerprint. The compiled executable and modules always come
from the build. Changing program code requires a new build. Use the matching
Metal library for the selected build.

On CUSA01740, press ○ at brightness, New Game and difficulty. Press × to
skip the opening. Move with the left stick, strike with □ and △. On iPhone
in landscape, slide anywhere in the right half of the gameplay area to
dodge, including over game buttons and outside the safe area. Moving more
than 4 points gives full tilt. A right-side game button waits 24 ms for a
swipe or registers a tap on earlier release. Sliding after a hold releases
the button and moves the stick. The floating gear keeps its menu and drag
gestures. A short swipe stays active for up to 120 ms from the first tilt.
Reversing, centering the stick or touching down again takes effect immediately.
The left stick starts where your thumb lands. Its base stays put inside
the ring, even at full tilt. Drag past the ring and the base moves just
enough to keep your thumb on its edge. When grabbed, move back and forth
across the center without lifting your thumb. Tap **L3+R3** at
the bottom center to press both stick buttons together. A physical
gamepad button hides the overlay. Touch the screen to show it again.

Open the floating gear → **编辑当前按键布局** and drag **整体不透明度**
to preview the opacity of all buttons and sticks together. **单键不透明度**
adjusts just the selected control. At 0% overall opacity the controls still
respond to touch. Landscape and portrait save separately.

Choose **虚拟按键皮肤** in **设置 → 操控** or **悬浮齿轮 → 操控设置**.
Both orientations use the same skin. The palette in **编辑当前按键布局**
previews the skin until you save or cancel. Changing the artwork preserves
button positions, touch targets and opacity. Classic labels remain the default.
To add a skin, register a unique preference ID, menu name, frame, glyphs and
colors in `PadSkin.h`. Both menus use that catalog. New artwork goes in
`PadArtwork.h` as native paths on a 100-unit grid. Images are cached only
in memory at the current control size and display scale.

In **设置 → 操控**, **游戏震动** turns game rumble on or off and **震动强度**
sets its strength from 0 to 100%. Rumble starts enabled at 100%. Turning it off
preserves the selected strength. Game rumble follows the active gamepad,
even when you use the touch controls.
With no gamepad connected, Play uses the iPhone's built-in haptics. A connected
gamepad without vibration support stays silent. The Mac Play test and devices
without built-in haptics need a compatible gamepad. Changing controllers or
leaving the iPhone app stops the current effect. **触感反馈强度** controls
touch button taps independently. Release the slider to preview the intensity.
The default displays as 42%. Set it to 0% to silence button taps.

The supplied opening sample contains only the start of the campaign and
parts of the cinematics. Full and compact layouts can be exercised with
repacked opening data. This does not establish full campaign compatibility.

### Game language and subtitles

On first use, Play follows the device's preferred languages in order.
Both Simplified and Traditional Chinese preferences select the game's
Traditional Chinese text and English audio. The game needs the Chinese
language file in the selected volume. Subtitles start enabled. Existing
in-game preferences take priority over these defaults.

For the Chinese demo, place the English BCAS25003 expansion
`rom-opening-extended.img` in `$IN`. The packer checks for the Poseidon
cinematic and later sea horse resources, verifies every original file after
decompression and adds only the Chinese WAD from the full CUSA01740 volume.

```sh
python3.12 -B packaging/ios/air_opening_extend.py --chinese \
  --input "$IN" --source "$BASE/iOS/romfs.img" \
  --out "$IN/rom-opening-extended-zh.img" --touchnx "$TN"
```

For a shorter sample, explicitly replace `--input "$IN"` with
`--base "$IN/rom-part.img"` and choose a different output name.
Distribute just the expanded Chinese volume as `rom-part.img` in the demo folder.
Select the new volume in Play. Automatic language selection and the subtitle default
require a rebuilt app. The same paired graphics image works with either volume.

## Build locally

[Prepare the private launcher artwork](../../docs/ios-launcher-preview/README.md)
once per build Mac before packaging Play. The three exported layers work
across builds and game editions, including the short demo.

Use an Apple Silicon Mac with macOS 26+, the full Xcode installation and
Metal toolchain, ARM64 Python 3.12, CMake, Ninja and SPIRV-Cross. The build takes
its compiler sources from the
[0.4.22 ARM64 Mac release](https://github.com/xPXavierx/gow3-macos-arm64/releases/tag/v0.4.22)
and the DMROMFS1 reader and tools from TouchNX revision
`a8f59d4e36ab41aa421d13a3e6d03f93455bfdcf`. Run from the repository root.
Adjust these paths for local inputs. Use a fresh build root outside the
checkout. FFmpeg needs a dependency path without spaces.

To generate a new Play image, supply the base `$IN/shaders.img` and the
matching CUSA01740 compiler caches. The importer resolves bindings,
converts vertex clip space and reuses exact guest functions. It puts the
iPhoneOS supplement and tables into `$OUT/iOS-Play/shaders.img` alongside
the guest and display libraries. Both the Mac replay and iPhone read this
same output. The IPA keeps the small pairing manifest and executable
compiler. Keep the cache and generated files out of Git.

```sh
BASE="$HOME/GOW3-Build"
IN="$BASE/Handoff"
APP="$BASE/God of War III.app"
TN="$HOME/projects/touchnx"
OUT="$BASE/play"
DEPS="$BASE/deps"
export GOW3_IOS_SHADER_CACHE="$BASE/host/User/cache/CUSA01740:$BASE/final-session/User/cache/CUSA01740"

git submodule update --init --recursive
python3.12 -B packaging/ios/play_deps.py --deps "$DEPS" --host --jobs 3
python3.12 -B packaging/ios/part.py --input "$IN" --root "$OUT" \
  --app "$APP" --touchnx "$TN" --play "$DEPS" --jobs 3 --host --frames 1200
GOW3_TEST_PLAY_DEPS="$DEPS" GOW3_TOUCHNX="$TN" python3.12 -B -m unittest discover -s tests -p 'test_ios_*.py'
```

`part.py` selects the first available volume in `$IN` in this order —
`rom-opening-extended-zh.img`, `rom-opening-extended.img`, then `rom-part.img`.
Use `--rom PATH` for an explicit choice. A failed check stops the build.

For an app-only rebuild, add `--shaders "/path/to/shaders.img"` to
`part.py --play` to reuse a combined package from any folder. This takes
precedence over the shader environment variables. With those unset, the
builder uses the combined `$IN/shaders.img` by default. Both paths verify
the image. An existing byte-identical output stays in place.

### Guest resource maps

New base conversions keep descriptor locations in `guest.json`. For a
prebuilt image such as `21c732`, point `GOW3_IOS_BINDING_CACHE` at the
original base directory containing paired `.spv` and v33 `.meta` files.
This is separate from the supplement inputs in `GOW3_IOS_SHADER_CACHE`.
The default for a standard dump is `GOW3-Data/User/cache/CUSA01740`
beside the outer `GOW3` directory. This applies to app-only rebuilds too.

Rebuild the app and its signed `Game/Pair.plist` together. The external
image stays unchanged. Check the build's `Guest bindings` summary. Missing
maps require the GCN resolver and can increase first-use compilation.
Mismatched module hashes, specializations or walker fingerprints stop the
build. See [the resource audit](SHADER_COVERAGE.md#compiler-resource-order).

### Game revisions and repeat builds

`build.py --play-deps ... --profile ...` detects the game revision from
the prepared profile and checks it against the local dump's title ID,
`APP_VER` and full `eboot.bin` digest. Add `--game-version CUSA01740@01.00`
to require that revision explicitly. This is currently the only supported
Play revision. The SFO field `VERSION` and the app's iOS build number
are independent of `APP_VER`.

Register another verified revision in `paired_profiles.game_versions()`
with a unique executable digest, loader manifest and the correct texture
semantics address. Check the preparation recipe, game patches, guest
instruction offsets, static inventory and renderer bindings for that
revision before enabling it. Use a separate output root for each revision.
Each IPA contains one loader and AOT entry. Neither the presets nor a
custom scene size selects a game revision.

Keep `_ios-arm64-build` on local storage across builds. The private
`play-sources` directory holds generated C keyed by boot bytes, function
and offset tables, recompiler, transformation code and environment.
The builder checks every source digest before use. Object reuse separately
checks target flags, compiler, headers, source and object bytes. Keep these
artifacts out of Git. A damaged source cache stops the build. Remove the
reported cache directory and rebuild to regenerate it.

To add candidates from the full game, follow the
[offline precompilation steps](SHADER_COVERAGE.md#precompile-the-linked-wad-programs).
Set `GOW3_IOS_PREBAKE="$OUT/merged/prebake.bin"` and
`GOW3_IOS_SHADER_REQUIREMENTS="$OUT/required.json"` before running `part.py`
without `--shaders`. Supply a combined image or set `GOW3_IOS_SHADER_CACHE`
to build the supplement. The new bank lives in the external image, changes
its fingerprint and requires a matching app build. Reuse the same image
for Mac replay. Keep the old image for previously paired apps.

To inspect the fingerprint or package existing iPhoneOS compiler output
separately, use the following commands.

```sh
python3.12 -B packaging/ios/shader_image.py --touchnx "$TN" \
  --image "$OUT/iOS-Play/shaders.img"
python3.12 -B packaging/ios/shader_image.py --touchnx "$TN" \
  --image "$IN/shaders.img" --native "$OUT/_ios-arm64-build/iphoneos/metal/native.plist" \
  --out "$OUT/repacked/shaders.img"
```

The two build commands accept `--host`. Omit it in both to build for iOS only. Keep
`--play` on the packaging command. The default diagnostic stops after a
textured frame. The extended diagnostic lacks the additional play shaders.
Use the play build for gameplay checks.

The build checks the ARM64 target, game code, IPA layout and Metal libraries.
The optional Mac check mounts the images and uses the same mobile renderer.
Readbacks go to `$OUT/_ios-arm64-build/play-checks/frame-*.png`. The controlled
exit prints `pending=End of bounded run`. Inspect the frames as well as the
exit status. The log separates new game frames from Metal outputs and
generated frames. None of these counters measure an iPhone display.

## Bundle identifiers and test packages

The default iOS play package uses `org.gow3apple.ios` (no `.play`).
To keep a test install separate, add `--bundle-suffix perf` to the build
command above. It produces `org.gow3apple.ios.perf` in
`iOS-Play/GOW3-CUSA01740-Test-perf-Unsigned.ipa`, labelled 战神 III 测试.
Use a single lowercase label, 1–32 ASCII letters/digits with optional internal
hyphens. The reserved `part` label is the default for the standalone opening
diagnostic (the `part.py` command without `--play`), which never shares the
play app's container. A test IPA does not replace files for the official build.
The full/compact shared bundle workflow uses the official ID only.

The old `org.gow3pc.ios.play` app is a different iOS app: a new official build
will not update it in place or automatically inherit its files, saves or
settings. Keep the old app and back up its data before switching.

## Optional GPU completion diagnostics

Ordinary iPhone and Mac builds omit the EOP writer tracker and snapshot
pool. GPU completion, label writes, interrupts, CPU readback and the
interactive presentation ring remain active. To inspect writer ownership
on a diagnostic build, set `G3_EOP_PROBE_BUILD=1` when running `part.py
--play` and its host check. Only such a build reads `G3_EOP_TRACE=1` or
`G3_EOP_SNAPSHOT=1` for this probe. Remove the build flag and rebuild
before release. The Play default uses the shared asynchronous writer.

## Audit shaders before signing

Follow [the offline CUSA01740 audit](SHADER_COVERAGE.md) with the original
dump, the paired iPhone shader image and the unsigned IPA. The audit is
mandatory for all Play signing, including test suffixes. Each package
must pass the same checks on the independent inventory, actual library
exports, resource layouts and executable routing. The report lists
descriptor values that can only be checked when a draw or dispatch arrives
under `runtime_checks`. An unsigned diagnostic build may help investigate
failures. Never distribute a diagnostic as a playable release.

## Sign locally

The builder writes `$OUT/iOS-Play/GOW3-CUSA01740.ipa` unsigned. The optional
signer uses an existing local identity and a registered-device profile that
covers the bundle ID in the IPA. An explicit profile for the old ID will be
rejected; an existing valid wildcard profile may already cover the new ID.
Set `PROFILE`, `IDENTITY` (the certificate fingerprint)
and `UDID` to your local values. The signer checks the device and certificate,
reopens the signed archive and verifies its signature and entitlements.

```sh
python3.12 -B packaging/ios/sign_play.py --root "$OUT" \
  --shader-requirements "$OUT/required.json" --shaders "$OUT/iOS-Play/shaders.img" --touchnx "$TN" \
  --deps "$DEPS" --profile "$PROFILE" --identity "$IDENTITY" --device "$UDID"
```

The official signed file is `$OUT/iOS-Play/GOW3-CUSA01740-Device.ipa`. For a
test build, pass the same `--bundle-suffix perf` to the signer; it writes
`GOW3-CUSA01740-Test-perf-Device.ipa` and will not replace the official package.

Before publishing an official package that has passed the signer's signature
checks, verify the release metadata locally. This rejects test and legacy IDs
even if someone renames the IPA. It does not upload anything.

```sh
python3.12 -B packaging/ios/sign_play.py --check-release "$OUT/iOS-Play/GOW3-CUSA01740-Device.ipa"
```

Keep the package, game-derived files, save data and provisioning profiles private.

### 启动器

- 首页底部的「游戏镜像」和「着色器」可打开文件选择器。发现多个镜像时，点「选择镜像」切换。着色器不匹配时，点红叉旁的「导入着色器」，选择报错条中指定编号的文件。资源就绪后可点「启动游戏」。
- 「设置」左边显示渲染分辨率、输出档位和原始帧率。动态模式显示渲染上限，自动帧率由游戏控制。运行中的实际渲染尺寸和帧率见性能浮窗。
- 点「设置」可切换「画面显示」「画面特效」「操控」和「诊断日志」。点箭头切换选项，或点数值打开列表。「恢复默认」只重置当前分区。

### 操控

- 在「设置 → 操控」里开关「游戏震动」，拖动「震动强度」滑杆调节强度（0–100%）。默认开启，强度 100%。关闭后保留原来的强度，重启后仍会记住这两项设置。
- 没连手柄时，支持触感反馈的 iPhone 会震动。连接后只让当前手柄震动，手柄不支持震动时手机也保持安静。切换手柄或退到后台会停止当前震动。触屏按键的轻触反馈独立生效。
- 在「设置 → 操控」或「悬浮齿轮 → 操控设置」里拖动「触感反馈强度」，松手时可试振一次。默认显示 42%，调到 0% 可关闭虚拟按键的触感反馈，不影响游戏震动。

### 原始帧率、帧缓冲和补帧

- 「设置 → 画面显示 → 帧缓冲」默认开启，切换后立即生效。参考 nxnative 的快照和显示队列，保留最近两张已完成的原始画面。两帧同时就绪时先显示较早的一张，最多落后一帧。关闭后直接选最新画面。补帧使用自己的队列。
- iPhone 固定 30 FPS 时，显示队列启动时可用一个帧周期建立缓冲，约 33 毫秒。它可以吸收短暂波动，持续渲染低于 30 FPS 时仍会掉帧。自动帧率和 Mac 窗口按需显示，不额外等待。画质、特效、游戏时钟和截图不变。

- 在「设置 → 画面显示」或游戏中的「快捷菜单 → 帧率」调整原始帧率，当前游戏立即生效并记住设置。默认「自动」沿用游戏节奏，固定上限有 **24、30、40、48、60、80、120 FPS**。过场和固定步长场景仍受游戏自身限制。
- 选择 24、30、40、48 或 60 FPS 后可以打开「补帧」。切换到自动、80 或 120 FPS 会关闭补帧。实际帧率取决于屏幕刷新率、游戏负载和系统限制。
- 补帧会增加显示延迟。低于 60 FPS 时按时间成对提交，60 FPS 时用显示回调安排中间帧。每两张连续原始画面最多生成一张中间帧，遇到停顿会重建历史。原始帧率已接近显示目标时不插帧。比如 120 Hz 屏幕上的 48 FPS 档最多送出 96 张不同时间点的画面。
- 未启用时域超分时，补帧按 nxnative 的画面尺寸上限缩放输入，短边小于 1080 时最多用 720p 的像素量，达到 1080 时最多用 1080p 的像素量。使用时域超分时，补帧保留重建尺寸。混合模式的空间超分同时作用于原帧和中间帧。游戏纹理、读回和截图仍取原始画面。

### 画面比例、输出分辨率和 MetalFX

- 在「设置 → 画面显示」或游戏内「悬浮齿轮 → 分辨率」里选「画面比例」。**铺满**（默认）使用整个横屏，**16:9** 和 **4:3** 会等比居中，空余区域留黑。竖屏时画面在按键上方。切换比例不移动虚拟按键。
- 游戏中切换比例时，相机视野、游戏界面和显示区域一起调整，无需重启，也不会裁切画面。以 16:9 为基准，宽屏向左右扩展，4:3 向上下扩展。固定档位和动态分辨率跟随当前比例。
- 「输出分辨率」可选 360p、432p、540p、720p、900p、1080p 或 **原生**（默认）。原生匹配当前显示区域的像素尺寸，其他档位按高度和画面比例计算。游戏中立即生效，iPhone 会记住选择。
- 内部渲染决定场景细节。游戏先把场景写到固定的 VideoOut，低分辨率场景的最终颜色用双线性采样缩放。常见的宽屏手机上 VideoOut 高 720 像素。调整输出只改变最后的显示尺寸，低于屏幕分辨率时系统会把画面铺满显示区域。游戏读回、截图、触控和动态分辨率不变。
- 在「画面显示」或快捷菜单的「分辨率」中，**MetalFX 超分**可选关闭（默认）、空间超分、时域超分和混合超分。设备不支持的模式会置灰。
- 空间超分沿用原有显示流程，放大最终画面。时域超分直接使用当前渲染尺寸的原帧、场景深度和相邻画面估算的运动矢量，先重建再补帧。没有三维场景的菜单和影片使用平面深度。切换渲染尺寸、投影或遇到断帧时重建历史。
- 混合超分按输出宽度除以当前渲染宽度计算倍率。放大不超过 2 倍时仅用时域超分，超过 2 倍时先用时域超分放大到 2 倍，再用空间超分放大到目标。比如 960×540 到 1920×1080 只用时域，640×360 到 1920×1080 先用时域到 1280×720，再用空间到 1920×1080。动态分辨率变化时按实际尺寸重算。
- Mac Play 窗口按 **⌘O** 选择相同的输出档位和 MetalFX 超分模式。本次窗口内生效。调整窗口大小后，相机跟随窗口比例。无窗口回放默认直接读取 VideoOut，切换比例后的截图通过 Metal 显示通道输出当前比例。

### 抗锯齿和画面特效

- 在「设置 → 画面特效」里选择 **2× MSAA**（默认）或 **1×**（关闭多重采样）。1× 可以减轻 GPU 负担，轮廓锯齿会更明显。切换后首次遇到多采样纹理时可能需要编译对应的着色器，无需更换着色器包。
- 动态阴影、环境光遮蔽、动态模糊、景深、泛光和软粒子默认全开，可以分别关闭。关闭泛光时保留主菜单、暂停和升级界面的合成效果。关闭软粒子时仍会绘制粒子，粒子和物体相交处的边缘会更明显。
- iPhone 会记住选择，下一次点「启动游戏」时生效。日志中的 `G3 Play quality` 记录本次采样数和各项开关。

### 游戏内快捷菜单和按键编辑

- 点悬浮齿轮打开快捷菜单。拖动齿轮可调整位置，重启后保留。未接手柄时，点「虚拟手柄」直接切换显示。接入手柄后，在「操控方式」里选择手柄或虚拟手柄。隐藏齿轮后，三指双击屏幕可重新显示。
- 在「设置 → 操控」或「悬浮齿轮 → 操控设置」里点「虚拟按键皮肤」，可选经典键位（默认）、白线圆键、斯巴达铜盾、墨迹彩标。横竖屏共用皮肤，换肤保留原来的布局、触控范围和不透明度。
- 在「编辑当前按键布局」面板底部点调色盘可预览皮肤。点「保存」同时保存皮肤和布局，点「取消」恢复编辑前的样式和布局。
- 「性能浮窗」有关闭、FPS 和性能三档。FPS 只显示实际上屏的帧率数字，性能模式还显示温度、慢帧比例、分辨率、CPU、GPU、内存和补帧耗时。「Metal 性能信息」可单独开关。
- 在「分辨率」里切换画面比例、选择渲染分辨率、开关动态分辨率，或调整输出分辨率和 MetalFX 超分模式。「帧率」里可以即时调整原始帧率和开关补帧。开启补帧或更换档位后，会先显示原帧，等帧间隔稳定后再插入中间帧。
- 点「完整设置」进入启动器设置页，点「返回游戏」继续当前游戏。齿轮不透明度在「操控」页调整。
- 选「编辑当前按键布局」，直接拖动按键，或从面板顶部的列表选键。金色实线标出按键大小，虚线标出触控范围。点眼睛隐藏或显示所选按键，隐藏的键仍可从列表找回。面板可拖动或收起。
- 拖动「整体不透明度」可同时调整所有按键和摇杆，实时预览效果。横屏默认 80%，竖屏默认 100%，调到 0% 仍可触控。「单键不透明度」只调整选中的按键或摇杆。
- 横屏和竖屏分别保存。点「还原」可恢复单键或当前方向的默认布局，点「保存」应用修改，点「取消」放弃本次修改。编辑时触屏操作不会发送给游戏，游戏仍在运行，建议先在游戏内暂停。
- iPhone 横屏时，右半屏的游戏按键和屏幕边缘都能起滑，超过 4 点就推满右摇杆。空白处起滑不用等。按键会留出 24 毫秒识别滑动，提前抬手算点按，长按后滑动会松开按键并转为右摇杆。悬浮齿轮仍可点击和拖动。
- iPhone 横屏时，左摇杆以手指落点为圆心。手指在外圈内移动时，即使推满，圆心也保持不动。滑出外圈后，圆心只移动超出的距离。被抓住时，拇指左右滑过圆心就能连续换向。
- 横屏左摇杆可以调整静止位置、大小和不透明度，右摇杆没有固定位置。竖屏可分别调整两个摇杆。

### 金手指（iPhone 和 Mac Play）

- iPhone 点悬浮齿轮 →「金手指」，Mac Play 窗口按 **⌘G**。每次启动默认全关，可单独切换或选「全部关闭」。
- 无限生命、无限魔法、无限道具能量、无限怒气在游戏下次更新对应数值时补满。红魂最大值在下次更新红魂时生效。无限二段跳允许在空中再次跳跃，其他动作限制仍然有效。
- 解锁混沌难度只改变游戏查询通关进度时的结果。先开启再进入难度选择，不会写入通关标记。
- **建议另存一份进度。** 关闭开关不会撤销已获得的红魂或已经保存的变化。

### 游戏中切换内部渲染尺寸

- 在「设置 → 画面显示」或悬浮齿轮 →「分辨率」中，分别选择「渲染分辨率」和「动态分辨率」。两项都能在游戏中切换，iPhone 会分别记住。默认固定 720p。
- 渲染分辨率依次为 **360p、432p、540p、720p、1080p、原生**。渲染和输出分辨率均用左箭头调低、右箭头调高，到两端后停止。原生使用游戏画面所在区域的屏幕像素，跟随画面比例和旋转，独立于输出分辨率。固定档位以 16:9 为基准，例如 1080p 档在 16:9 下为 1920 × 1080，在 4:3 下为 1920 × 1440。
- 开启动态分辨率时，所选尺寸是渲染上限。更换档位或选择原生都保留开关状态。关闭后立即固定在所选尺寸。动态模式以 60 FPS 为目标，从 432p 或更低的所选上限起步，按实际新绘制速度和 GPU 耗时逐档调整。低档为 360p、432p、540p，负载允许时可升到 720p、900p、1080p 和更高，最高到所选尺寸。上限低于 360p 时使用该尺寸。
- 动态模式独立于 HUD 和性能诊断。重载时每 6 次新绘制检查一次。连续两组平均帧间隔达到 22 ms 且 GPU 累计耗时达到 17 ms/帧就降一档。如果两组都达到 33 ms 和 25 ms/帧，就一次降两档，最低降到 360p 或更低的所选上限。
- 轻度超时时仍按每 30 次新绘制检查，连续两组平均帧间隔超过 17.5 ms 且 GPU 累计耗时超过 14 ms/帧才降一档。连续八组平均帧间隔低于 17 ms 且 GPU 耗时低于 9.5 ms/帧才升一档，重载会清除升档计数。显示上限、输出档位和游戏速度仍由原设置控制。
- 在 Mac Play 窗口按 **⌘R** 可选择渲染档位和开关动态分辨率。Mac 在 540p 及以上额外检查连续两组各 6 次新绘制，若每组平均帧间隔达到 19 ms 且 GPU 耗时达到 14 ms/帧，就提前降一档。
- Mac Play 和无窗口回放可用 `G3_SCENE_SIZE=1080p` 或 `native` 等设置档位，用 `G3_SCENE_DYNAMIC=1` 开启动态分辨率。`G3_SCENE_SIZE=auto60` 使用默认档位并开启动态分辨率。仅无窗口回放可用 `G3_SCENE_SIZE=1099x637` 测试指定像素尺寸。回放的原生尺寸取自 `G3_TEST_VIEWPORT`，默认 1280 × 720。运行中将文本文件原子移入工作目录，使用 `scene-size` 设置档位（无窗口回放也接受像素宽高），`scene-dynamic` 写入 `0` 或 `1` 切换开关，`picture-size` 写入 `宽x高` 改变显示区域。回放读取后会删除文件。
- 尺寸以整像素为单位，每边 1 至 16384，还受设备显存预算限制。切换在帧边界生效，保留颜色、深度和模板内容。全尺寸目标使用输入的宽高，半尺寸目标各自向上取整。阴影、素材和屏幕输出尺寸独立。游戏内 UI 随场景一起绘制，触摸控件和系统菜单使用屏幕坐标。
- 游戏的逻辑 VideoOut 和读回布局在启动时确定。切换比例会更新相机投影，单独更改渲染像素数会保留当前视野。发布包只包含 `Game/` 下的一份启动镜像和一套 AOT，`Pair.plist` 的 `internal_profiles` 使用 schema 2。旧双镜像包需要重新打包。

### 纹理溯源（iPhone 和 Mac Play）

用于排查贴图花屏、错位和纹理绑定失败。默认关闭。请先记下存档和复现场景。

1. 在读档或进入目标区域**之前**，打开 iPhone 的悬浮齿轮 → 纹理溯源 → 开始记录。Mac Play 按 **⌘T** 选择「开始记录」。
2. 两分钟内看到异常时，再打开同一菜单选「抓取下一帧」。抓取会等待 Metal 完成工作，可能暂停片刻。若纹理槽绑定失败，记录期间会直接保存错误信息，不用手动按抓取。可以选「停止记录」取消。
3. 重新打开菜单查看结果。iPhone 可点「分享上次报告」，或到「文件 → 我的 iPhone → 战神 III」取 `TextureTrace.json`。Mac 菜单会显示本次 User 目录下的完整路径。每次成功导出都会覆盖上一份，失败、取消或超时会保留旧文件。请核对 `timeUTC`。报告只包含描述信息和校验值，不含纹理像素、游戏内存、存档或截图。

| 报告内容 | 如何判断 |
| --- | --- |
| `kind=bindingFailure` | 查看 `failure.stage`、`slot`（从 0 开始）、`format`、`tile`、尺寸和 Metal 类型。`actualMetalType=null` 表示未取得纹理。这类报告不读取尚未完成的 GPU 工作。 |
| `kind=frame` | `compared` 是实际比对的纹理数。为 0 时换一帧重试。先看 `guestMetalDifferences` 和 `wadGuestDifferences`，再在 `textures` 里找对应材质。 |
| `guestVsMetal=false` | 绑定时的游戏内存按独立算法还原后，与 Metal 纹理不同。查看 `firstDifferentBlockXY`（4×4 像素块坐标），检查上传、排列和缓存失效。 |
| `source=wadRange` | `wad` 和 `offset` 是最近一次覆盖排列输入的文件区间。`wadVsGuest=false` 时检查读取后对数据的处理。地址可能复用，差异本身不足以认定文件损坏。 |
| `source=unknown/partial/unmatched` | 缺少完整的读取或排列历史，例如在记录前就已加载。没有来源的纹理不计入 WAD 比对。`lastObservedWrite` 只追踪已接入的 DMA、内存写回和 GPU 读回，不覆盖所有 CPU 指令。 |

仅抓取一帧里首次绑定的共享只读 2D BC1–5、BC7 材质（tile 13，mip 0）。不抓渲染目标和深度。每次最多 256 项、单项 8 MiB、游戏内存快照合计 24 MiB。报告分别统计不支持、超预算和读取失败。全部比对一致时，可继续检查其他纹理、采样器和着色器。

无窗口 Mac 回放在隔离的测试目录中设置 `G3_TEXTURE_TRACE=1` 启动，看到问题时在该进程的工作目录创建空文件 `trace-textures`。回放会消费这个文件，报告写到传入的 User 目录。

### iPhone 性能诊断（默认关闭）
从「设置 → 诊断日志」点选「性能诊断」，再开始游戏。勾选状态会记住，所有信息写入「文件 → 我的 iPhone → 战神 III → log.txt」，无需创建或编辑 `env.txt`。显式开启或关闭优先；以前没有改过菜单选项时，仍兼容 `G3_METAL_STATS` 的旧启动设置。排查结束可取消勾选，下次启动游戏生效。此项不改变分辨率、帧率上限、着色器、存档或游戏输入。

- `preplay-performance-diagnostics` 确认本次生效，`GNM worker CPU ... worker wall ...` 分开报告线程 CPU 时间与经过时间。
- `Metal 4 policy` 每 60 次输出记录当前提交槽位上限、长通道拆分阈值、提前提交阈值和编码线程每批命令上限。`Metal 4 uniform snapshots` 每 60 个 GNM 作业记录常量复用开关、命中次数和节省的临时缓冲大小。两组数据的统计区间可能不同。
- `Metal 4 GPU spans` 合并本组收到的游戏队列 GPU 执行区间。每次输出平均覆盖 `covered_ms` 毫秒，区间之间平均空档合计 `gap_ms` 毫秒，其中紧跟查询提交的部分为 `after_query_ms`。整组最长空档为 `max_gap_ms` 毫秒。无有效区间、时间戳异常或区间表溢出时省略这四项。显示队列可以利用这些空档。各类提交按结束原因分组，`query` 可能包含此前的几百次绘制。
- 同一行的 `resizes` 和 `merged_resizes` 分别统计本组实际编码的 VideoOut 缩放次数和省下的重复次数。只有同一批命令中源、目标纹理都相同的连续更新才能合并。读回、拍快照、换纹理或提交前先完成缩放。游戏绘制仍使用原场景纹理。
- Mac 和 iPhone 共用同一规则。若一个 GNM 作业等待已提交的遮挡查询至少 4 ms，下一个作业可以在另一个尚未完成的查询后提前提交一批绘制。阈值取上次等待前的绘制数减 224，最低为 224。只用已结束的通道，此后队列忙时不再提前提交。查询写回和完成通知顺序不变。`query_leads` 和 `lead_draws` 分别统计本组提前提交的批次和绘制总数。
- `Metal 4 scanout` 每 60 次 VideoOut 复制报告提交到 GPU 开始的时间、GPU 执行时间、完成到线程唤醒的时间及走独立队列的次数。看 `Metal 4 result waits` 时，注意提交线程等查询结果的时间会与 GPU 绘制重叠。
- 性能诊断开启时，`pso-hitch` 也会记录现场着色器在管线创建前超过 2 ms 的阶段。`live-ps-resolve` 包含片元程序匹配、翻译和绑定，`live-ps-library` 包含创建或等待 Metal 库。顶点程序用 `live-vs-` 前缀。
- `present-actual-intervals` 的 `last_render` 是报告时最近一次已记录的新绘制尺寸（未知时为 0x0），`host_samples` 是客体 2× 表面对应的宿主采样数。窗口内可能发生过切换。
- 看卡顿时读 `present-actual-intervals` 的 `p99_ms`、`max_ms` 和 `low1_fps`。在同一前台会话中，按有效上屏时间去重、排序，保留跨窗口的间隔。`intervals` 是间隔总数，`low1_count` 是最慢 1% 的数量（向上取整），`low1_fps` 是这些间隔平均秒数的倒数。窗口小于等于 100 个间隔时只看最慢一次。`valid=0` 时不读这些数值。这些数据只反映该窗口的上屏节奏，可能包含重复画面。
- `present-pacing` 在每 300 次完成的 VideoOut 拷贝，或约 5–6 秒内仍有呈现/拷贝反馈时，分别统计显示机会、上限延迟、真正的正呈现时间、重复环形缓冲画面、已确认或未知的来源。低运动菜单不必等 300 次。来源只计已确认提交的来宾绘制代次，不能当作像素变化或用翻页数代替实际显示确认。每段含前后台代次，回调可以跨越统计边界。

### 游戏内 FPS（Mac / iPhone）
- Mac Metal 4 Play 用 `G3_MAC_FPS_LIMIT` 选同一组固定帧率，默认值 `0` 允许可变步长场景不限帧。窗口模式默认开启帧缓冲，设 `G3_FRAME_BUFFERING=0` 可关闭。可设 `G3_MAC_WINDOW=1 G3_MAC_FPS_LIMIT=30 G3_FRAMEGEN=1` 试用补帧。无窗口和不支持的帧率组合会拒绝开启。
- 用 `tests/mac_battle.py run` 对照同一程序时，传 `--fps-limit` 加所选帧率或 0。脚本会核对启动日志中的实际设置，忽略外部环境里的帧率上限和补帧开关。
- 用 `python3 tests/mac_battle.py analyze --log play.log --outputs 5581 7020` 复算指定战斗段。起止编号包含在内，须覆盖完整的 60 帧统计组，且前一帧有新绘制记录。报告分开列出新绘制 FPS、1% low、像素变化，以及帧间隔超过 60、70、90 FPS 各自时间预算的比例。
- 和 [GOW3rehooked](https://github.com/cuesta4/GOW3rehooked/tree/1b226a9) 一样，高帧率时用实际经过的时间推进游戏。两个平台都对相邻两次计时取平均，遇到暂停或长时间卡顿时清除历史。VideoOut 使用 [nxnative](https://github.com/seedds/nxnative) 的帧调度器，不限帧时使用零周期，仍等待真实 GPU 结果和画面复制完成。
- Mac Metal 4 显示新绘制帧率与内部渲染尺寸，例如 `58.4 FPS · 1280×720`。按 **F** 隐藏或恢复；启动前可设 `G3_FPS_HUD=0`。无窗口与跑分模式不创建 HUD。
- iPhone HUD 沿用 TouchNX 左上角的竖排样式。显示温度状态、实际上屏 FPS、内部渲染和上屏分辨率（如 `540p➞1080p`）、进程 CPU 与内存。内部尺寸来自完成的游戏绘制，输出尺寸来自已上屏的 drawable。缺少采样时显示 `--`。
- 帧率按整数显示。有补帧上屏时，性能模式显示 `30➞60 FPS`，FPS 模式显示 `30➞60`。箭头左边是上屏原帧率，右边是加上补帧后的总帧率。下方「补帧」一行显示补帧耗时（毫秒）。
- 慢帧统计最近 30 秒已上屏原帧的间隔，排除生成帧，间隔超过目标周期的 1.5 倍就计入。非整除刷新率按较长的刷新间隔计算。切换目标、旋转屏幕或暂停会重置统计。
- GPU 百分比按渲染与补帧的 Metal 4 执行时间估算应用负载。不同队列可能重叠，最高显示 100%。GPU 毫秒数按每次新绘制平均，补帧毫秒数按每次成功生成平均。只显示 FPS 时停止额外采样，动态分辨率的独立计时保持不变。

### 退后台、返回游戏与日志（iPhone）
离开活动场景时，停止获取 drawable 和接收新 GPU 提交；已提交的工作继续由
Metal 的真实反馈结束，游戏 fence 不会被提前置为完成。UIKit 不等待它。返回
活动场景时重新请求画面，音频输出在活动状态按需重建；Metal 等待的超时只算前台
活动时间。如果遇到真正的游戏 GPU 命令失败，会记录并停止，不会假装成功。

启动 App 后在「文件 → 浏览 → 我的 iPhone → 战神 III」可找 `log.txt`；
`log.prev.txt` 保留上一段。每份最多 256 KiB。记录启动、后台/前台、在途
GPU、首帧，以及筛选后的 ARM64、GNM、Metal 与 VideoOut 实际诊断；
不保存任意客体文本、逐帧数据、存档、路径或凭据。详见
[日志格式和边界](../../docs/ios-device-log.md)。

在「文件 → 我的 iPhone → 战神 III」中，完整版和精简版使用 `save/`，
开场版使用 `opening/save/`。自动存档在对应目录的 `AUTOSAVE/SAVEDATA`。
退出游戏后再复制整个 `save` 文件夹，以保留各存档的元数据。

更新后首次启动对应版本时，应用会把旧存档从私有的 Application Support
移到上述目录。如果目标目录已存在，应用会提示先将其改名，避免覆盖。
Mac 回放和首战诊断仍使用各自的独立目录。

### Metal 4 手动对照（Mac / iPhone）

两端都只认精确的 `0` / `1`，未设置或无效值保留默认。iPhone 可写入
`Documents/env.txt` 后重启。两端普通 Play 使用[相同的提交和内存复用设置](../../docs/metal4-strict-native-play-defaults.md)。

- `G3_UNIFORM_SNAPSHOTS=0` 关闭只读常量复用，用于对照。默认开启，仅在同一编码器中复用映射和内容均未改变的常量。
- `G3_STRICT_BARRIERS=1` 在额外的客体边界结束渲染 pass；`0` 不增加等待。
- `G3_COMMON_COLOR_LOAD=0` 切到两端同一旧版诊断：需保留的目标继续 Load，
  否则清成洋红以标出没画到的像素。
- `G3_MAC_WRITER_EXPERIMENT=0`（历史命名）让两端注册目标的全屏写入改为同步等待。
- `GOW3_NO_MSAA=1` 将客体 2× 表面改为宿主 1×。iPhone 启动器里手动选过的采样数优先，恢复默认后重新读取环境设置。首战诊断包仍固定使用 2×。
- Mac Play 可用环境变量 `G3_DYNAMIC_SHADOWS`、`G3_SSAO`、`G3_MOTION_BLUR`、`G3_DEPTH_OF_FIELD`、`G3_BLOOM`、`G3_SOFT_PARTICLES` 分别控制上述六项特效，`0` 关闭，`1` 开启。iPhone 请使用「画面特效」页。

### 启动像素校验（Mac / iPhone）

两端启动阶段的 CPU 像素校验默认关闭；同样在启动环境或 iPhone 的 `Documents/env.txt`
写 `G3_RENDER_READBACK_PROBE=1` 才开启。它检查最早的帧缓冲及深度/模板像素，
不会开启每帧读回；正常游戏必需的曝光、查询与同步不受影响。

### Metal 4 管线缓存（Mac / iPhone）

普通 Play 两端默认开启 `G3_PSO_ARCHIVE`（本机二进制归档）和
`G3_PSO_MANIFEST`（读 TSV 做启动预热）。各用 `0` 关闭或 `1` 启用，互不依赖，
跑分和首战诊断默认关闭两项。正常 Play 关闭启动预热仍会记录运行时已见到的
描述；不会读取、改写或迁移旧 Mac 的专用 JSON。iPhone 可写入
`Documents/env.txt` 并重启（启动环境优先）；Mac 设实际游戏进程环境变量。
归档关闭时使用原编译器，现存归档文件不删除。两平台设备目录和身份分开，不
共用归档文件。参见 [共用 PSO 缓存](../../docs/metal4-shared-pso-cache.md)。

游戏仍使用离线 Metal 着色器库；第一次遇到新管线才在设备上创建。
在「文件 → 我的 iPhone → 战神 III → shader-cache」可见两部分（不纳入 iCloud 备份）：

- `pso_user.tsv` 保存已用的 GOW3 render / compute 描述，最多 32,768 条、64 MiB。
  此 TSV 不兼容 nxnative 的 NVN 格式。旧私有缓存保留原状，不自动迁移。
- `pso_archive/*.mtl4a`：Metal 4 CaptureBinaries 保存的原生归档。按 GPU、
  OS、着色器库和兼容版本分隔；直接用 Metal 4 archive 查找完整描述。
  普通管线每批最多 64 条，最多 64 份归档、合计 96 MiB，单份最多 24 MiB。
  App 私下保留校验记录，Metal 只打开通过校验的隔离副本；手动导入或修改的归档和
  符号链接不会使用。
  私有索引按完整描述定位文件，缺失时由 Metal 的实际命中重建。嵌入式绘制和
  Compute 通过已验证的配对库摘要复用，恢复后仍检查反射。固定封面、gamma 和 depth resolve
  启动管线仍走原路径。缺失、过期或不兼容就用同一个 Metal 4 编译器重新创建。

iPhone 普通 Play 点开始后，在黑色准备页显示实际完成的着色器库数量，再显示
经校验、去重后的 PSO 预热处理数量。清单扫描期间数量未知，使用活动指示器，
不显示估算百分比。后台任务读取归档并预热，不阻塞 UIKit；游戏启动线程至多
额外观察预热 20 秒，仍未完成的任务继续在后台队列处理。切换归档批次时，
清单预热线程每次最多等 0.5 秒让出写入位置，实际绘制可立即接手排队中的管线。
可选管线预热失败会计入失败数并保留错误码，实际请求时照原逻辑按需重试。
没接受任何条目或关闭 G3_PSO_MANIFEST 时不显示管线计数。Mac 启动行为不变。
写盘与编译分代隔开；退后台仍只请求异步写盘，不假定 iOS 一定给足够时间完成。可手动删除 shader-cache 重建；不会涉及游戏存档。可以从
`Documents/log.txt` 区分 `pso-descriptor-prewarm` 和 `pso-archive-hit`，
以及 `pso-archive-session` 累计命中/缺失。退后台记录的 `pso-compile-session`
按成功编译的来源分别累计，`prep` 是启动归档准备，`warm` 是后台预热，
`demand` 是按需编译，`unkeyed` 是没有可缓存描述的直接编译。
`spWarm` 单列 `warm` 中来自 SpartanPort 预测清单的成功编译次数，归档命中不计入。
归档缺失次数包含启动探测，定位战斗中现编要看对应时段的计数增量。
同次退后台的 `shader-live-session` 把绘制着色器和管线分开统计。Mac 回放
在等待测试归档完成时也输出这一行。`translatedVS` 和 `translatedPS` 是本次运行
新翻译的顶点和片段程序次数。`libraryWarm`、`libraryDemand` 分别统计在预热
和实际请求时，由已校验的现场记录成功创建的 Metal 库。`knownSource` 是两者中
启动时已有相同源码的次数。复用内存中的库、合并并发请求不会增加这些计数。
重启后可用已保存的源码重新创建库，同时命中原有管线归档。
`pso-archive-index` 记录实际查档次数 `probes`、索引指向但 Metal 拒绝的次数
`rejected`、合并的旧文件数 `mergedFiles`、淘汰文件数 `evicted` 和合并时的后台
编译次数 `rebuilds`。这部分后台编译单独计数。
Metal 归档内容由系统管理，命中不
代表已经识别档内是机器码还是 IR。Mac 普通 Play 使用独立本机归档，跑分默认不读写二进制。

### 随 App 发的 PSO seed（Mac / iPhone）

打包与采集审核先查 `packaging/ios/pso_seeds/<完整 shader_id>.tsv`。该文件存在时，
编号不匹配、清单为空或条目无效都会报错。`9ff786` 图形包要求 Git 中的实采清单和
下方的 SpartanPort 预测清单都在，缺任一份就停止打包。其他图形包缺少实采清单时
才检查 `packaging/ios/pso_manifest.tsv` 的完整编号。构建日志会显示通过验证的条数，
缺少匹配清单时会显示警告。
签名 App 将所选清单放在 `Game/pso_manifest.tsv`，所有内部渲染尺寸共用一份。
同目录 `Pair.plist` 固定长度、SHA-256 和着色器 ID。
新生成的外置 `shaders.img` 不含管线清单。迁移时，启动器也接受配对中明确列出的
旧镜像（旧布局与成员逐项认证），但仍只使用 App 内的 seed；已有合格旧镜像
无需重下，也不会为了清单变动重建本机 PSO 缓存。正常 Play 用同一后台队列先读
本机 user TSV，再读 seed。两份各限 32,768 条、64 MiB，按完整描述去重，忽略调用标签。
启动时最多取 768 行，优先取最近的本机记录，为随包实采清单预留最多 384 行。
两边可以用对方剩下的名额。SpartanPort 的 `sp/` 行不填启动空位，玩家实际用过的
描述仍可从本机记录预热。其余内置绘制描述只有在顶点函数、片元函数、采样数和
首个颜色附件格式都与一次成功请求相同时才参与预测。每组最多追加 1 条，
每局最多追加 16 条。常驻上限仍为 1,024 个 PSO，后台最多两项在途。
1× 模式跳过 2× 管线预热。2× 模式仍需要 1× 和 2× 两种管线。
前 128 条、本机历史末尾最多 32 条、现场和嵌入式管线、战斗材质预测项、
缺少索引的条目进入预热队列。其余已有索引的
静态管线首次使用时从归档加载，日志记为 `indexedDeferred`。只有实际请求
成功才更新用户清单。`G3_PSO_MANIFEST=0` 同时跳过两份启动清单。
seed 只是预热建议，实时绑定、着色器选择和归档校验照旧。它接受 guest、supplement
的固定导出和配对 `prebake.bin` 内以 SHA-256 定位的库（bank 3）。每次都检查阶段。
运行时生成的变体（bank 2）、代码、设备归档和缓存地址不能写入 seed。

#### 导入 SpartanPort 战役清单

Git 已收录 `packaging/ios/pso_seeds/spartan/<完整 shader_id>.tsv` 中的 13,643 条
Metal 描述。新工作区直接构建即可。打包时按完整 `shader_id` 配对，保留实采记录的
顺序，再追加去重后的预测项。Mac 和 iPhone Play 共用 `Game/Pair.plist` 和
`Game/pso_manifest.tsv`，各自在设备上编译管线。更新清单后需重新构建 App，
外置图形包不变。

仅在重新转换时，才需要在支持 Metal 4 的 Apple Silicon Mac 上使用
[CUSA01623.spm 固定版本](https://github.com/FelipePrado0/SpartanPort/blob/e5a68b43f692023cdc3ad9fb59a5b39b2d480358/shaders/CUSA01623.spm)
和 CUSA01740 的 `9ff786` 配对图形包。工具会验证输入文件的 SHA-256、完整
`shader_id` 和 Pair。源端的二进制结构跟随构建变化，其他版本需要先核对结构和程序。
使用构建该图形包的 Play 依赖目录，包含 macOS 的 `libgcn_recompiler.a`。

```sh
python3.12 -B packaging/ios/spartan_pso.py \
  --spm /path/to/CUSA01623.spm --touchnx "$TN" --deps "$DEPS" \
  --image /path/to/shaders-9ff786.img --pair /path/to/Game/Pair.plist \
  --work /path/to/existing/mac-build-directory \
  --capture /path/to/pso_seed_capture.tsv --install
```

`--capture` 可省略或重复，只用于比对完整描述。省略 `--install` 只统计。
脚本读取源管线的采样数、颜色格式、写掩码、混合状态和顶点输入，从本机 Metal
图形包选择函数。遇到多种可能的预编译库、缺少阶段或不支持的图元会分别计数。
每个唯一候选都经过 Play 解码、重新编码和 Mac 原生 MTL4Compiler 编译。
结果按源记录和不同的 Metal 描述分别统计，编译通过的数量不能预测真机命中率。

`--install` 更新仓库中的预测清单。核对转换报告和差异后，连同
`tests/test_ios_spartan_pso.py` 中的校验值和条数一起提交。原始 `.spm`、
着色器库和设备缓存留在本机。

需要收集时，Mac 启动环境或 iPhone 的 `Documents/env.txt` 设
`G3_PSO_CAPTURE_SEED=1`。从运行所用的 `shader-cache` 取
`pso_seed_capture.tsv`（iPhone 在“文件”可见；Mac 在既有私有缓存路径）。
这是本次会话成功请求的固定库和预编译库 PSO，保留首次遇到顺序，不把后台预热、历史
`pso_user.tsv` 和 live 描述混进来，也不声称每个请求都已绘制。每次采样后把捕获
文件另存再跑下一轮；用文件修改时间和图形包身份核对来源。捕获默认关。

先检查，不写文件：

```sh
python3 packaging/ios/update_pso_manifest.py \
  --touchnx /path/to/touchnx --image /path/to/shaders.img \
  --pair /path/to/Game/Pair.plist --capture /path/to/pso_seed_capture.tsv
```

按首次遇到顺序重复 `--capture`。合并时先保留原清单，再按完整管线描述去重，
相同描述只保留首次出现的调用标签。同一着色器组合的采样数、混合状态或顶点布局
不同，仍会分别收录。审核通过后用工具输出的 64 位 `shader_id` 命名文件，
加 `--output packaging/ios/pso_seeds/<完整 shader_id>.tsv` 原子更新对应清单。
不要用图形包文件名中的六位短编号。工具需要原配图形包和
`Pair.plist`，核对整个图形镜像、`shader_id`、静态库导出及阶段，再检查
描述字段；旧 `pso_user.tsv` 的设备标识不足以证明来源，不能直接转入。
捕获文件可编辑，不是不可伪造的运行证明。运行时仍用正式 Metal 描述解析器
重建、往返验证并校验阶段。一个 seed 只对应一个精确 shader_id；
换图形包后请重新收集，不复制旧条目。默认版本库 seed 若绑定其他图形包，
打包和更新时不继承它的记录，不阻止新版本构建；手工指定不匹配的 seed
或 `--base` 仍会被拒绝。以后更新清单只重打 App，`--play-shaders` 可复用同一无清单
图形包；`--play-legacy-shaders` 指定本次仍接受的原发行旧镜像。首次迁移如果把含 TSV 的
旧镜像传给 `--play-shaders`，打包器会另存无清单版本并自动记录旧包配对，不改原文件。
也可用 `shader_image.py --touchnx ... --image 原包 --strip-legacy-pso --out 新包`
单独制作无清单镜像。去掉旧成员不改基础着色器哈希/短编号，但改变镜像整体 SHA；
发布必须附配对正确的 App。无需签新设备归档或将归档提交 Git。

参考：nxnative `ae275e9e` 的 `dm/gfx/nvn/nvn_mtl.m` 与
`7a47d1c5e`；TouchNX `d3e2fc38` 的
`adapters/nxnative/tools/merge_pso.py`（收集后的扩展表实例 `e0924634`）。
nxnative 的实际 seed 更新 `58f74014f`（#261）只将 1.4.3 的 M2 iPad
指定路线捕获按首次顺序收录，明确不宣称整游戏覆盖。GOW3 也保留采样边界，
保留 GOW3 的 Metal 4 后台预热实现；iPhone 准备界面沿用 TouchNX 390c2b35 的
黑色进度页布局，不移植 TouchNX 的系统后台编译授权或跨阶段估时。

### Graphics integrity and startup

A fresh Play Pair.plist pins the volume index and the shader library,
native supplement, manifest, seed, per-recipe bytes and prebake index.
Startup verifies the data it reads; the large prebake bank is not scanned.
The loader authenticates the exact retained prebake header and lookup
tables before using their per-object GCN and Metal payload hashes.
Lazy reads use the same open file descriptor and verify object data
before use. A short graphics fingerprint is a label, not a trust anchor.
Older Pair.plist files without the member schema do one complete SHA-256
scan at launch; malformed new schemas are rejected, not downgraded.
Offline packaging and signing still verify the complete image hash.

On the 741,204,666-byte B22 graphics pack, the measured prebake index is
12,091,096 bytes. Native/Metal and other eager assets sum to about 40 MB;
including the two current index consumers, the fast path reads about 64 MB
of logical graphics payload before gameplay. This does not include
filesystem overhead or first-use shader reads. Three warmed filesystem
runs per arm on the Mac mini (same image, no device/UI/GPU initialization)
measured 49.13–49.64 ms for volume verification plus both table loads
versus 379.83–408.19 ms for the legacy path. This is not iPhone boot time.

### Play audio during slow frames

Mac Play and iPhone use the same per-port FIFO. At 48 kHz and 256 frames
per block, playback starts with eight real blocks (42.7 ms of audio, about
37 ms to collect after the first block). After an empty queue and a gap of
at least two periods, Play refills and fades in over 96 frames (2 ms).
A longer stall can still be audible. A buffer return alone does not prove
that the device has run out of samples.

The dedicated `brbDriver` thread requests a preemptible 2.5 ms CPU budget
per guest period. The `audio-deadline` line reports the kernel status and
actual budget. Late batches catch up with at least 85% of a period between
wakes. Other guest threads retain their usual scheduling. The device callback
only releases buffers and updates counters. Audio statistics omit inactive
iPhone sessions and report pending prefill blocks as `priming`.

### iPhone audio recovery without a game overlay

Game audio mixes with music from other apps. Starting or stopping music
should leave the game audible. After a system interruption ends, a running
game resumes audio when its scene is active, even if iOS recommends against
resuming media playback. The game listens for resumption recommendations
on iOS 27+ and interruption notifications on iOS 26. Duplicate notifications
do not mute the game. Entering the background deactivates the session.

After a private output disconnects, park game audio until the same device
returns. Never automatically switch to the speaker or override the volume.
A current system interruption or media services loss still blocks output.
After a media reset, use Play or the system unmute gesture to restore sound.
Ordinary game and controller input does not release these holds.

### Resident draw PSOs and demand-first prewarm

The shared Metal 4 renderer uses the vendored nxnative exact byte-key hash
map for indexed draws (152-byte key) and post-processing (48-byte key).
These maps grow on demand up to the prior budget of 1,024 each. Under
pressure the second-chance ring removes one older owner, never the whole
map. The shared descriptor cache also retains its previous combined
budget of 1,024 completed render/compute states, comparing full exact
descriptor bytes. Resident entries are kept in addition to the refs
owned by the draw, replay batch, and GPU flight through completion.

Live translation slots allocate a fresh token on replacement. The indexed
view retires all obsolete keys for that token immediately, on either
shader side, and drops both reverse links on retirement or pressure
eviction. This prevents stale generations and their key metadata from
growing with time. No Apple model/OS-specific count or estimated Metal
driver byte cost is assumed. The vendor hash table's behavior on bucket
allocation failure is unchanged.

Prewarm admits only validated immutable seed/user descriptor rows
(including exact scoped live companions) with two speculative slots:
one active utility job and one queued. Only the worker that claims
a raw row realizes a live library. A distinct exact MSL request can
proceed while another is compiling; the same one joins a single publisher.
The bank lock only guards ownership, not native compilation. Following
nxnative 7385d9c7 `pso_pend_slot/start/take`, a draw takes an exact
queued descriptor and builds on the demand path, or waits only for the
same native compile that already started. New speculation yields to
active demand. A verified draw may retry a failed speculative decode
or compile once on the demand path, never as a second speculative job. Screen teardown cancels queued work without waiting on
Metal. On a static geometry cache miss the renderer may inspect the
next draw in the same PM4 chunk (64 packets, 512 words at most). Only
a blend or write-mask change with unchanged active attachments qualifies.
The worker receives a copied Metal descriptor and no guest pointers.
Indirect commands, predicates, barriers or changed shader registers stop
the scan. The draw always resolves its own actual state.

Fixtures cover 65,536 exact keys churning through the validated budget,
hot-key residency, independent GPU-flight refs, repeated two-sided live
token retirement, index bounds, demand priority, and byte-identical
checked live output with warm archive plus bounded startup prewarm.

The Metal preparation screen distinguishes two PSO operations after loading the
shipped shader libraries. An optional **archive preparation** first checks the
13 explicitly reviewed Build 25 expansion rows selected by exact content from
the signed seed. It does not use a user TSV as expansion input or retain those
temporary PSOs. Only misses are compiled for the current device archive; success
requires publication through the existing archive trust path and an exact
recipe lookup afterward. A warm or unavailable expansion needs no separate
progress phase. Failure or a bounded persistence timeout falls through to the
normal supported renderer, with no completion marker on disk claiming success.
The ordinary **live PSO warmup** then uses the signed seed plus the device's own
`pso_user.tsv`, loading archive hits into the resident cache and compiling
remaining supported misses. Each phase shows its own measured completed/total
count rather than guessing a global time percentage. The existing startup UI
deadline still prevents a stalled native compiler from keeping the game closed.
