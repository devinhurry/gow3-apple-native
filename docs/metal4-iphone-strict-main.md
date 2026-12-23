# 严格版：iPhone 复用当前主线 Mac Metal 4 路径

基线为本地与远端同一 `main@6d1f5251bb6dfd7e6084696d67d9dcea1e116cda`。此分支不改变 Mac 的算法、默认设置或构建。以同一工具链和产物依赖分别重新编译并链接两份完整 Mac arm64 Play，再比较整个执行文件；比较不通过就不能交付。iPhone 仍是静态 ARM64 AOT ＋原生 Metal 4，不替换采样或省略绘制。

## 第一批：删除分支

`Screen.m::finishGeometry` 中原仅 Mac 执行的 allocator 时间推进现在两端调用同一个 `G3MetalReplay::advanceFrame`，仍然在成功的 `G3_SEAL` 或 `G3_QUERY` 后执行。原先的 Mac 统计仍只编进 Mac；不移动提交、查询或 GPU 完成等待。失败、只结束编码器、普通读回、谓词、内存标签与 DMA 等待不推进。每次实际提交仍受原 allocator 计数、最后 GPU fence 和设备在途上限约束。没有改 split、QoS、内存预算、纹理模式或 AOT 级别来代替分支删除。

Mini 夹具用真实 Play renderer 对象（替换测试入口但无 ROM），从 `G3Screen.display.flush` 驱动 Metal 4。在共享事件门后发出两次成功 seal，确认上一 job 的 allocator 尚被 GPU 持有时，下一 job 不再复用上一代；query 解门后按原顺序完成。注入失败的 seal/query 验证不推进；取回、谓词、标签及 DMA 仍走同步。在已构建的 Mac Play 上执行：

```sh
python3.12 -B tests/check_ios_job_epoch.py <play-work> <ff-macosx/dist>
```

iPhoneOS 的编译与链接验证包含相同的 `finishGeometry` 路径，不能代替在 iPhone 上的性能或后台恢复测试。

## 暂时必须保留的边界

| 调用点 | 保留与下一道删除门槛 |
|---|---|
| `Screen.m::drawGuest` 的非 indexed 输出（`slot < 16`） | iPhone 保留原 drain；Mac GPU-only 路径在没有 CPU 诊断读回时直接 submit。除真实 CPU 读回必须等待外，还要为指定 VideoOut 槽证明 guest 期望的 writer、实际入队及读完成后才重用；随后才用同一个 Mac submit 路径。只看 `_renderedSlots` 不足：`Geometry.inc` 的 indexed 路径可能在 encoder 未封口时就置位。 |
| `Screen.m::prepare` 启用 Recorder、`Bootstrap.c::scanout_frame` 延迟发布／环 | 当前 `g3_submit` 和 `submit_flip` 将工作发往不同串行队列。`g3_submit_done` 只置一个标记；下次 GNM submit 才排队清前缀，不能拿它给本次 flip 关联目标 writer。等待整条 GNM 队列可能撞上 guest 对 flip 的反向等待。应把 guest 已证实的 writer 元组送入现有 `VideoOutOrder.h` 在实际 enqueue 处发布，持有真实存储直到 consumer 读完，再接现有 Mac 环与 Recorder；保留同槽失效、重复 flip、延迟反馈、暂停、失败无事件的测试。不能用最新已完成图像或录制命令的存在猜目标。 |
| UIKit/AppKit、Metal SDK、MobileLifecycle、真正的 CPU 读回 | 这些是系统适配与依赖保证，不是重复渲染算法。iPhone 继续在物理 commit 处按场景准入，后台退场不改变 guest 工作失败语义；曝光、查询、谓词、标签、DMA 和真正取像素仍有原同步。 |

本批未启动游戏或手机，不声称帧率改善，也不称两端已完全统一。
