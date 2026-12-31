# Apple Silicon 首次连续翻片的 Metal 停顿

在 GitHub Actions 的两台原生 arm64 主机上，修复前 12 轮中有 11 轮在前十次翻片出现超过半秒的停顿。修复后 12 轮没有再出现超过半秒的停顿。单次延迟仍有波动，macOS 15 第三轮出现过 491.73 ms。

## 同机复测

每个系统上各启动 6 对新进程，在同一个 Actions 任务内交替先后顺序。下表的 P99 和总耗时取六轮中位数，变化比例用未经四舍五入的值计算。详细记录包含波动较大的轮次。

| 系统 | 按键至正确主图提交 P99 | P99 变化 | 连续 140 次总耗时 | 总耗时变化 | 前十次内最慢一次的中位数 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [macOS 26.7.3](26/README.md) | 78.23 → 50.35 ms | −35.6% | 3.233 → 2.595 s | −19.7% | 689.15 → 140.24 ms |
| [macOS 15.8.3](15/README.md) | 104.23 → 57.34 ms | −45.0% | 3.529 → 2.820 s | −20.1% | 684.99 → 128.70 ms |

- macOS 26 的 P99 有 5 轮下降，整轮耗时 6 轮都缩短。P50 从 16.33 ms 变为 16.40 ms。首次提交中位数从 299.89 ms 降至 284.88 ms，最慢一次翻片从 828.82 ms 降至 240.67 ms。
- macOS 15 的 P99 和整轮耗时各有 5 轮改善。第 3 轮 P99 和总耗时均升高。首次提交中位数从 262.79 ms 升至 291.64 ms，首次提交与整轮翻片耗时相加后取中位数，从 3.90 s 降至 3.13 s。
- [上一轮的 143.31 ms](../macos-3.2.0/README.md) 来自上一个 Actions 任务当时的六轮 P99 中位数。本次在每台主机上都重新构建和测量了旧版，避免混入不同机器、时间和负载的差异。

## 定位与修复

之前只要预读完成而主图不变，查看器就单独标记胶片带区域需要重绘。快速连翻时，局部重绘与主图更新交错。macOS 26 三次原版诊断中，最慢按键分别有 720 ms 在等待绘制、883 ms 在获取 Metal 可绘制对象、885 ms 在主线程排队。这三轮中纹理上传单次最多约 34 ms，编码 mipmap 单次最多约 2.3 ms。

两种系统都试了九组条件，每组各启动三次。关闭 mipmap、关闭显示同步、改变可绘制对象数量，仍能观察到长停顿。隐藏胶片带，或保留胶片带并让解码回调走统一视图刷新路径，均显著降低了最慢一次的中位数。这将可稳定复现的触发条件缩小到胶片带局部刷新路径。仅凭应用计时无法确定系统合成器或驱动内部的具体行为。

[修复](https://github.com/KnightSin/AlphaRawViewer/commit/f7de01c17c85100ea908d06f3d8646c07b5a11e6)将已合并的解码通知交给 `updatePhoto`，由 AppKit 统一调度界面刷新。主图帧未变时 `setPhoto` 仍会直接返回，工具栏仍按状态变化刷新。保留胶片带、侧栏、原始纹理质量、显示同步、方向键节奏和默认预读设置。没有增加等待、预热轮次或删除任何首次按键。

## 测量范围与复现

每轮都从首张打开相同的 36 个独立 NEF / CR3 样片副本。扫描结束且主图提交后等待一个 16.667 ms 间隔，接着按每秒 60 次的目标节拍发送方向键，每 35 次反向。只有正确的照片已提交才继续发键。首张提交单独统计，整轮总耗时从第一次发键到最后一次主图提交，包含发键间隔。每轮 P99 取排序后第 139 个值，遗漏一次孤立长停顿的可能性较高，因此同时保留最慢值与前十次的最大值。

正式复测共 3,360 次按键，诊断另有 7,560 次。两种系统的任务均报告 3 个逻辑 CPU、Apple Paravirtual device、1366 × 768 视口和 1 倍缩放。按键终点为 Metal 命令提交，未等待最终显示器刷新。实体 Mac、Retina 屏幕和其他图库仍需验证。

| 系统 | 诊断运行 | 正式对照 | 逐次延迟 | 每轮最慢按键的诊断分段 |
| --- | --- | --- | --- | --- |
| macOS 26 | [九组诊断](https://github.com/KnightSin/AlphaRawViewer/actions/runs/53000892632) | [六轮对照](https://github.com/KnightSin/AlphaRawViewer/actions/runs/53002412017) | [CSV](26/nav.csv) | [CSV](26/diagnostics.csv) |
| macOS 15 | [九组诊断](https://github.com/KnightSin/AlphaRawViewer/actions/runs/53001322531) | [六轮对照](https://github.com/KnightSin/AlphaRawViewer/actions/runs/53003456318) | [CSV](15/nav.csv) | [CSV](15/diagnostics.csv) |

正式对照的旧版固定为 [05f4871](https://github.com/KnightSin/AlphaRawViewer/commit/05f487123b062128e1638b25c53e088d8ce76050)。修复版为 [f7de01c](https://github.com/KnightSin/AlphaRawViewer/commit/f7de01c17c85100ea908d06f3d8646c07b5a11e6)，[daa82b2](https://github.com/KnightSin/AlphaRawViewer/commit/daa82b27ad6197505f68d7ffbd8608763949f4be) 只更新测试说明。九组实验开关保留在[诊断提交](https://github.com/KnightSin/AlphaRawViewer/commit/e7ca1cf77396f2080212c97102da9000bcf71fb7)中。当前分支可用 `[burst]` 做同机对照，`[trace]` 单独记录当前版本的分段时间。详见[测试步骤](../../../macos/perf/README.md)。
