# Metal 4 PSO 磁盘缓存：共用实现，不共用产物

## 什么时候加入

- 2026-12-23 15:15（北京），`557adeb`：Mac 与 iPhone 共用进程内的渲染管线去重、描述符清单和后台预热。描述符是管线配方，已有 `metallib` 也不等于已有设备本地 PSO 二进制。重启后只读描述符仍可调用编译器。
- 当日 22:31，`5dc6c3d`：在已有 `G3MetalPipelines` 中接入 `G3MetalArchive`，参考 nxnative `ae275e9e` 的 `CaptureBinaries`/epoch/直接查归档。归档保存 Metal 实际编译出的渲染和计算 PSO。工程两端原已编译归档源码，但普通入口只给 iPhone 配置了磁盘归档。
- 当日 22:36，`cb84bfd`：iPhone 改用原有的 `Documents/shader-cache` 位置，并为 Files 可见文件加入应用私有收据、自有文件校验和私有快照。iPhone 的三处路径、匹配身份、正常开关与首战诊断隔离在本改动中均保持原样。

## Mac / iPhone 共用一个开关

普通 Play 不设环境变量就启用同一 Metal 4 二进制缓存策略。两端只认 `G3_PSO_ARCHIVE`：`0` 关闭二进制归档，`1` 显式开启，包括跑分和首战诊断；其它进程环境值一律关闭。基准/首战/独立探针未显式开启时不访问二进制归档。旧 Mac 专用变量已移除，没有兼容别名；切换配置请用新名字并重启。iPhone 可以把相同一行写进 `Documents/env.txt`（只接受 `0` 或 `1`；启动环境值优先）。Mac 把它放到实际 Play 启动命令的环境中。

归档关闭不会跳过任何 PSO 编译。Mac 保留非归档路径的 `pipeline-manifest-v1.json`，iPhone 不读写上次归档的 Files 索引/私有收据；两端仍继续进程内缓存和正常编译。启用时，Mac 使用 `~/Library/Caches/GOW3Metal4/mac-metal4-pso-v1` 下的 `shader-cache/pso_archive`、索引 `shader-cache/pso_user.tsv` 与 `integrity`（收据及非阻塞进程锁）；iPhone 保持原有 `Documents/shader-cache` 与私有 Caches 收据。两边不互读文件，也不移植身份。

两端实际复用同一描述符键/队列、局部 Metal 编译、二进制捕获/回读、大小上限和普通编译回退。Mac 单独按平台/SDK/Clang、系统确切 build（Apple GPU 驱动随系统发布）、Metal 设备架构/名称/registry ID、实际 guest/supplement metallib 的内容及描述符 ABI 匹配；系统、工具链、库或设备变了均可失效。仍要求 Metal 4 设备与 API 接受归档。禁止把归档作为跨平台拷贝或发布物，不把它与按 SDK 生成的 metallib 混淆。Apple 文档：[MTL4Archive](https://developer.apple.com/documentation/metal/mtl4archive)、[MTL4PipelineDataSetSerializer](https://developer.apple.com/documentation/metal/mtl4pipelinedatasetserializer)。

首次缺失、读取未就绪、文件损坏、匹配失败、失效收据、Metal 拒绝或另一 Mac 进程持有归档锁时仍按原描述符编译；能安全捕获的 miss 可在后台写出新归档，不能则使用原编译器。保留真实渲染、反射与错误处理。正常运行不等待磁盘队列；极早首次需求仍可能编译，不能假定每次启动第一帧都命中。

## 实测范围

在 Mac mini Apple M2，macOS 27.2（26B123）、Xcode 27.2（27B52），运行 `python3 tests/test_ios_pipelines.py`。独立进程、临时独立 Caches、Metal API Validation，非游戏、非真机 iPhone。

| 路径 | Binary render / compute hit | 捕获编译 / 新归档 | 普通编译 render / compute |
| --- | ---: | ---: | ---: |
| Mac 显式关闭 / 跑分未指定 | 0 / 0 | 0 / 0 | 1 / 1 |
| 普通 Play 无变量冷启 | 0 / 0 | 2 / 1 | 0 / 0 |
| 普通 Play 无变量暖启 / 跑分显式开启后暖启 | 1 / 1 | 0 / 0 | 0 / 0 |
| 更改库身份、损坏归档、移入 iPhone 存储布局的完整归档与收据 | 各 0 / 0 | 各 2 / 1 | 各 0 / 0 |
| 租约占用、路径符号链接 | 各 0 / 0 | 各 0 / 0 | 各 1 / 1 |

暖开测试将普通编译器设成失败。用同一个已暖目录显式关闭时，普通编译照常运行，归档字节不变；旧 Mac 变量设为反向值不影响已验证的选择；逐字节对比各路径的 16×16 BGRA 渲染结果和 16 个计算结果，均一致，并各自与固定期望值比较。也重跑原 iPhone 启动策略对应的 Files 布局、收据、损坏/导入/软链接、历史清单与并发预热夹具，及 iPhoneOS arm64 SDK 两种 Play 配置（普通、首战诊断）编译。没有 iPhone 真机、整场景启动耗时或 FPS 结论。
