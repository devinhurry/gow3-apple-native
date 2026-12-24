# Metal 4 PSO 磁盘缓存：共用实现，不共用产物

## 什么时候加入

- 2026-12-23 15:15（北京），`557adeb`：Mac 与 iPhone 共用进程内的渲染管线去重、描述符清单和后台预热。描述符是管线配方，已有 `metallib` 也不等于已有设备本地 PSO 二进制。重启后只读描述符仍可调用编译器。
- 当日 22:31，`5dc6c3d`：在已有 `G3MetalPipelines` 中接入 `G3MetalArchive`，参考 nxnative `ae275e9e` 的 `CaptureBinaries`/epoch/直接查归档。归档保存 Metal 实际编译出的渲染和计算 PSO。工程两端原已编译归档源码，但普通入口只给 iPhone 配置了磁盘归档。
- 当日 22:36，`cb84bfd`：iPhone 改用原有的 `Documents/shader-cache` 位置，并为 Files 可见文件加入应用私有收据、自有文件校验和私有快照。iPhone 的三处路径、匹配身份、正常开关与首战诊断隔离在本改动中均保持原样。

## Mac 试用（早期历史）

下述是首次试用版的开关；当前严格 Play 默认见 [PSO 和周期日志](metal4-strict-default-pso-and-logs.md)。

在已有原生 Mac Play 启动命令前加 `G3_MAC_PSO_ARCHIVE=1`，必须是实际游戏进程的环境变量；清除或其他值均保留原来只读写描述符清单的默认行为。测试工具已有从当前终端环境启动的入口；未把开关加入系统、GUI 或发布默认。此选项使用 `~/Library/Caches/GOW3Metal4/mac-metal4-pso-v1`，其下 `shader-cache/pso_archive` 是本机归档、`shader-cache/pso_user.tsv` 是索引、`integrity` 是收据和非阻塞进程锁。不读取 iPhone 二进制/描述符索引或覆盖普通 Mac 的 `pipeline-manifest-v1.json`。

两端实际复用同一描述符键/队列、局部 Metal 编译、二进制捕获/回读、大小上限和普通编译回退。Mac 单独按平台/SDK/Clang、系统确切 build（Apple GPU 驱动随系统发布）、Metal 设备架构/名称/registry ID、实际 guest/supplement metallib 的内容及描述符 ABI 匹配；系统、工具链、库或设备变了均可失效。仍要求 Metal 4 设备与 API 接受归档。禁止把归档作为跨平台拷贝或发布物，不把它与按 SDK 生成的 metallib 混淆。Apple 文档：[MTL4Archive](https://developer.apple.com/documentation/metal/mtl4archive)、[MTL4PipelineDataSetSerializer](https://developer.apple.com/documentation/metal/mtl4pipelinedatasetserializer)。

首次缺失、读取未就绪、文件损坏、匹配失败、失效收据、Metal 拒绝或另一 Mac 进程持有归档锁时仍按原描述符编译；能安全捕获的 miss 可在后台写出新归档，不能则使用原编译器。保留真实渲染、反射与错误处理。正常运行不等待磁盘队列；极早首次需求仍可能编译，不能假定每次启动第一帧都命中。

## 实测范围

在 Mac mini Apple M2，macOS 27.2（26B123）、Xcode 27.2（27B52），运行 `python3 tests/test_ios_pipelines.py`。独立进程、临时独立 Caches、Metal API Validation，非游戏、非真机 iPhone。

| 路径 | Binary render / compute hit | 捕获编译 / 新归档 | 普通编译 render / compute |
| --- | ---: | ---: | ---: |
| Mac 默认关闭 | 0 / 0 | 0 / 0 | 1 / 1 |
| Mac 冷开 | 0 / 0 | 2 / 1 | 0 / 0 |
| 新进程 Mac 暖开 | 1 / 1 | 0 / 0 | 0 / 0 |
| 更改库身份、损坏归档、移入 iPhone 存储布局的完整归档与收据 | 各 0 / 0 | 各 2 / 1 | 各 0 / 0 |
| 租约占用、路径符号链接 | 各 0 / 0 | 各 0 / 0 | 各 1 / 1 |

暖开测试将普通编译器设成失败；逐字节对比各路径的 16×16 BGRA 渲染结果和 16 个计算结果，均一致，并各自与固定期望值比较。也重跑原 iPhone 启动策略对应的 Files 布局、收据、损坏/导入/软链接、历史清单与并发预热夹具，及 iPhoneOS arm64 SDK 编译。没有 iPhone 真机、整场景启动耗时或 FPS 结论。
