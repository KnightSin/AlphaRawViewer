# 原生翻片与目录扫描基准

只在 `macos` 分支上运行。工作流读取推送中最后一条提交说明。

- `[perf]` 在两台原生 Mac 上分别构建当前查看器和固定的 [优化前版本](https://github.com/KnightSin/AlphaRawViewer/commit/a4ebdc0d48d3846f9cb5d748d9fa5167de22e488)。同一任务内共用编译器、编译选项、可执行文件名、解码库、样片、测量代码和窗口尺寸。两版的窗口、浏览、绘制与队列代码来自各自源树。
- `[perf-win]` 另开 Windows 任务，取出 [Windows 3.2.0](https://github.com/KnightSin/AlphaRawViewer/tree/82318dd7ef9ce568b46dbe3c40ee16b6cdeb4e8d)，仅在一次性检出目录中给 CMake 添加测试目标，链接原版 `c2host`。Windows 程序源码、发布流程和用户数据保持原样。
- 以上两个标记可同时使用。交叉编译只核对产物，无运行成绩。普通提交继续跑功能测试。测试程序与测量开关不进入分发的应用。

## Apple Silicon 首次连续翻片

单独使用以下标记，常规的原生窗口测试和交叉编译照常执行。仅原生 arm64 任务启动额外测量，下载该任务的 `burst-arm64` 制品可取得逐次数据。

- `[ui] [metal] [burst] [arm15] [pace]` 在 `macos-15` 和 `macos-26` 两台 Apple Silicon 运行器上各做 24 轮三版本对照。macOS 26 复测使用固定系统标签和独立的并发组，同组新提交仍会替代上一轮。每轮交替运行首张加速版 `d0af7ae`（prior）、崩溃修复版 `fedbf29`（baseline）与当前提交（optimized），每 6 轮覆盖所有运行顺序。每版每轮启动新进程并核验 140 张主图提交。另对 NEF、CR3 和文件夹各做 12 轮三版本直接打开。两个对照共用同一批当前版样本。最后单独跑 8 对 `fedbf29` 和当前版的诊断，跟踪首批 Metal 命令、重绘合并与恢复。诊断不计入正式成绩。
- 在 `[pace]` 组合后加 `[unpaced]`，正式对照和 Metal 诊断都结束后，使用同一批可执行文件再做 12 轮三版本持续翻片压力测试。启动、首键前的一个间隔、样片和匹配检查不变。从第 2 键起，确认前一张主图提交后直接发下一键，没有每秒 60 键的目标节拍。仍保留相同的应答轮询、5 秒超时和逐键校验。单独记录在 `burst-arm64/unpaced/`，包含 `unpaced=1`，不合并到正式成绩，也不重复直接打开测试。未限速的吞吐不代表实际屏幕刷新率。
- `[ui] [metal] [burst] [arm15] [first]` 复测首图与连续翻片。两个 Apple Silicon 系统各自重新构建同一份[初始基线 3159149](https://github.com/KnightSin/AlphaRawViewer/commit/31591490eda1c34c71264285dbeb6837267edafb)和本次提交。每个系统先交替运行 20 对 140 次翻片，再分别对 NEF、CR3、文件夹入口运行 10 对直接打开测试。每次使用全新进程。最后另跑 8 对带诊断的翻片。两版使用同一份测量驱动、相同样片与窗口尺寸。常规 Intel、交叉编译、Windows 3.2.0 截图对照不变。
- 在这些标记后附加 `[tail]`，在同一台运行器另外构建[上个首张预览实现 d0af7ae](https://github.com/KnightSin/AlphaRawViewer/commit/d0af7ae36077a4ffb8cd15fc5600dde1b2e2083b)。在两组正式计时都结束后再单独采集诊断。第二组结果存放在 `burst-arm64/prior/`，包括另行运行的 20 对连续翻片和每个入口 10 对直接打开。两组各自重新启动进程，分别与对应基线配对。比较峰值时同时检查 `slowest` 和 `over100`，避免将单次峰值的变化解释为每轮的普遍变化。
- `[ui] [metal] [burst] [arm15]` 针对共享自绘界面出现的第二、第三次翻片停顿。以[共享自绘 UI 版本 88d86b5](https://github.com/KnightSin/AlphaRawViewer/commit/88d86b531e79f43648cdf871559d2a29859131db)为基线。两台原生 Apple Silicon 主机分别运行 macOS 15 和 `macos-latest`，各自在同一个任务内重新构建两版，交替先后各跑 12 轮。常规窗口操作、Intel 原生测试、交叉编译和七组界面检查仍执行。两个 Actions 运行分别提供自己的 `burst-arm64` 制品。去掉 `[ui]` 可单独测试一个系统。
- `[ui] [burst]` 用[界面改造前的版本](https://github.com/KnightSin/AlphaRawViewer/commit/2e4c824a820c4fa6b1dada6361e85327c505b874)作为同机对照，同时运行[跨平台界面检查](../ui/README.md)。制品中的 `baseline` 是对照版本，`optimized` 是当前提交，标签只区分版本，具体快慢以数据为准。
- 单独使用 `[burst]` 时同机对比当前代码和[出现首次连翻停顿的 05f4871](https://github.com/KnightSin/AlphaRawViewer/commit/05f487123b062128e1638b25c53e088d8ce76050)。使用相同编译参数、进程名、样片和按键代码。各运行六次，每轮交换先后顺序。两版均保留胶片带、信息栏、纹理缩略层和默认的 Metal 同步设置。无需创建两个万张目录。
- `[trace]` 对当前版本单独运行六次，增加分段诊断。各阶段时间戳先记在内存中，最后一次按键后再写出。每轮单独保存一份按键序号与各阶段耗时的 CSV。诊断代码只在 `viewer_trace` 目标中启用。
- `[arm15]` 可搭配上述任一标记，在 macOS 15 上原生构建和测试。默认沿用 `macos-latest`。不同主机的成绩分开解读。

### 首张与按键的计时区别

`first_photo_ms` 从初始化 AppKit 之前计到第一张正确照片提交 Metal，包含应用启动、窗口创建、扫描和解码中实际发生的等待。若目录扫描仍在进行，按键测试沿用原来的 `initial_ms` 作为起步条件。两者之间可能相差一次或多次提交。计时内不预先翻片，不减少预览尺寸。驱动核对选中路径、相机型号和实际使用的缓存帧。

`[first]` 的 `open.csv` 按三种入口单独计时。测试进程直接打开图库中的第一份 NEF、第一份 CR3 或其目录，没有调用翻片用的 `Navigation` 构造函数预先检查目录。程序核对 36 个项目、打开的文件、相机和预览尺寸。文件复制及完整性验证在独立的测试准备阶段完成。各轮共用系统文件缓存，不能等同于重新启动电脑后的冷读取。

测试驱动还记录启动过程中的四个时间戳。`app_ready_ms` 为进入 AppKit 启动完成回调，`window_ready_ms` 为窗口创建后即将初始化主视图，`viewer_ready_ms` 为主视图初始化完成，`open_request_ms` 为发起打开请求。四者均以原来的启动计时起点为零，单位为毫秒。三版仍以首张正确照片提交作为 `first_photo_ms` 的终点。

`nav.csv` 保存每轮全部 140 个延迟。每轮 `key_p99` 为按耗时排序后第 139 个值，一次极端停顿可能不会改变它。`trials.csv` 保留 `second`、`third` 和两者较大值 `key23`，另按 50、100、250、500 毫秒分别记录严格超过阈值的按键数 `over50`、`over100`、`over250`、`over500`。每轮先取较大值，再计算跨轮中位数。`first` 是第一次按键，`first3` 是前三键中的最大耗时，`first3_over100` 为前三键中超过 100 毫秒的次数。`first3_wait_ms` 是前三次按键中最长的等待绘制时间。三版在同一个测试驱动中保存前三键的四段时间，所有按键完成后才输出 `key1_queue_ms`、`key1_input_ms`、`key1_waiting_ms`、`key1_draw_ms` 及第 2、3 键对应字段。分段使用主线程时间戳，和工作线程总耗时可有微小差异。

三版的基准驱动在同一个 `MTKView.currentDrawable` 读取点前后读取单调时钟。只调用一次原有 getter，不替换系统方法，不添加 GPU 回调。对前三键和主线程最慢键，`key1_before_surface_ms`、`key1_surface_ms`、`key1_after_surface_ms` 把最终绘制入口至提交拆为获取缓冲前、获取缓冲、返回后至主图提交。相应前缀为 `key2`、`key3` 和 `phase`。驱动会核对三段之和。前段包含可能发生的纹理上传，若首次尝试上传后延迟重试，先前的上传耗时计在重试区间。获取缓冲耗时包含调用过程中线程被暂停的时间，不能直接推算 GPU 运行时长。这个读取点只在基准目标内计时。

三版正式计时共用的驱动还会复用绘制入口时间戳。前三键的 `key1_attempts`、`key2_attempts`、`key3_attempts` 统计提交对应照片前进入绘制代理的次数，包含成功的一次。`key1_retry_ms` 等字段是第一次到最终一次进入绘制的时间，已包含在等待绘制中。只有一次尝试时为零。`phase_attempts` 和 `phase_retry_ms` 对应主线程测得的最慢键 `phase_key`。重试也可能源于未取得显示缓冲或其他刷新，单凭次数不能确定 GPU 队列已满。`summary.md` 给出新旧版本的中位数、变化比例和逐对下降的轮数，并单列全部轮次中最慢一次所在的轮次与按键序号、第二或第三次超过 250 毫秒的轮数。同时查看 `first10`（前十次中最慢）、`key_p100`（整轮最慢）、`slowest`（从 1 开始的按键序号）、`over250`（超过 250 ms 的次数）及 `elapsed_ms`（第一次发送到第 140 次提交，包括按键之间的间隔）。`initial_ms` 从创建 AppKit 应用前计至扫描已结束且首张主图提交，排除测试准备与构建样片的时间。`initial_plus_burst_ms` 为 `initial_ms` 与整轮用时之和，未计二者之间的实际间隔。`first_post_gap_ms` 记录从 `initial_ms` 截止时刻到发键线程实际投递首键的间隔，可能因线程启动和调度而超过目标值。`last_submit_ms` 从启动计时起点算至第 140 次正确照片的主线程提交点，包含该间隔。由于主线程和发键线程的采样位置不同，三者相加可有微小差异。所有时间均为毫秒。

当前 Apple Silicon 版从 AppKit 初始化前开始并行准备首次使用的渲染器，用一张 16 × 16 的纹理和独立的 [Metal 命令队列](https://developer.apple.com/documentation/metal/setting-up-a-command-structure)离屏运行缩略层生成和照片着色器。编译照片管线前先提交缩略层生成，编译结束后再提交第二次离屏绘制。窗口队列不等待离屏队列的完成通知，两者仍会共享同一 GPU。首张计时从请求预备工作之前开始。两个基线沿用原有的窗口初始化与离屏清屏时机。它不申请窗口 drawable，不进入屏幕提交数、按键序号和前 16 个屏幕绘制命令。独立诊断的 `trials.csv` 中，`warmup_start_ms` 表示从初始化 AppKit 到准备提交离屏命令的时间，`warmup_mips_ms` 和 `warmup_done_ms` 分别表示从第一次准备提交到缩略层命令、最后一个离屏命令成功完成回调的时间。旧版离屏清屏只有一个命令，`warmup_mips_ms` 记为 −1。`buffers-*.csv` 的 `before_gpu_ms` 和 `after_gpu_ms` 对应当前版在准备呈现前至 GPU 执行开始、GPU 执行结束至进入诊断完成处理程序的间隔。使用驱动时钟和 `CACurrentMediaTime`，时间不可用时记为 −1。准备工作失败时查看器仍能正常尝试绘制，诊断任务会报错。

`trace/trials.csv` 的 `launch_return_ms` 与 `first_turn_ms` 记录从启动至 `openURL` 返回、以及此时投递的主队列回调开始执行的毫秒数。`key1_queue_paint_ms`、`key1_waiting_paint_ms` 分别是排队与等待绘制期间，主线程在 `updateLayer` 中绘制共享界面的重叠时间。第 2、3 键同理。`phase_queue_paint_ms`、`phase_waiting_paint_ms` 则对应主线程最慢的一键。三个版本共用同一套时间戳，正式、诊断和不限速连翻均记录。`desktop_pre_ms` 统计投递第一键之前与共享界面绘制重叠的时间，`desktop_ms` 和 `desktop_calls` 给出投递第一键起至提交最后一张图之间与 `updateLayer` 交叠的毫秒数和调用次数。一次回调可跨过投递时间，只计相交部分。统计包括很快返回的回调与线程调度时间。每个进程最多记录 1,024 次调用，超限即报错。

逐键诊断 CSV 中的 `from_launch` 是按键发送时刻相对于 AppKit 初始化起点的毫秒数。后续各列依次记录主线程排队、按键处理、等待绘制、获取 drawable、准备命令和纹理、上传像素、编码缩略层、编码渲染、安排呈现和提交命令的 CPU 耗时。未上传新纹理时相应分段为零。`submitted`、`completed` 和 `completed_after` 分别给出调用前已提交的命令数、调用前与返回时已收到的完成回调数。`updates` 和 `copies` 记录当前绘制前自绘图层的累计更新次数和其中回退到一次性位图的次数。`phase_key` 和四个阶段的毫秒数取自原有主线程诊断，与工作线程统计的最慢按键各用自己的计时点。

三版还共用原有的主线程提交与发键时间戳，检查 139 个相邻按键之间的间隔。每段从上一张正确主图提交算到下一键投递，含主动等待目标节拍、轮询及线程调度。`gap_sum_ms`、`gap_p50_ms`、`gap_p99_ms`、`gap_peak_ms` 分别为整轮间隔总和、中位数、第 138 小和最长的间隔。`gap_after_key` 是最长间隔前的按键序号，`gap_over50` 是超过 50 毫秒的间隔数。间隔均计入 `elapsed_ms`。由于主线程与发键线程的采样位置有别，间隔之和与整轮耗时减去全部按键耗时的结果可能稍有差异。测试不改变原有发键线程、节拍和等待实现。

为了区分耗时发生在应答轮询还是定速等待，发键线程在等待目标节拍前多读一次单调时钟，并把时间戳和原目标时刻一起随事件传递。`ack_sum_ms` 是上一次主线程记录提交到发键线程看到应答的累计时间，包含正确性检查、轮询与调度。`paced_sum_ms` 是应答以后按原目标节拍还需等待的时间，以实际间隔为上限。`late_sum_ms` 是目标等待以外、应答后至实际投递的额外时间，可能包含休眠超时和线程调度。三项之和等于 `gap_sum_ms`。对应的 `*_peak_ms` 和 `*_over50` 给出各项最大值与超过 50 毫秒的次数。`gap_ack_ms`、`gap_paced_ms` 和 `gap_late_ms` 是最长间隔中三项各自的时间。不限速测试排除第一键前的间隔后，主动等待恒为零。

使用 `[metal] [burst]` 时，所有正式对照结束后才在 `trace/` 运行六轮诊断。加上 `[first]` 或 `[pace]` 时，两版交替各跑八轮，分段记录分别在 `trace/baseline/` 和 `trace/optimized/`，汇总表和全部按键在 `trace/`。每轮的 `buffers-N.csv` 记录前 16 个屏幕绘制命令，包含首张和可能重复提交的首图。命令序号与方向键序号分别计数。`scheduled_ms` 和 `completed_ms` 分别从安排呈现前计到调度回调和完成回调。这两个数包含回调本身的调度等待。`gpu_ms` 为驱动报告的 [GPUEndTime](https://developer.apple.com/documentation/metal/mtlcommandbuffer/gpuendtime?language=objc) 与 [GPUStartTime](https://developer.apple.com/documentation/metal/mtlcommandbuffer/gpustarttime?language=objc) 之差。`presented_ms` 取自系统的 [presentedTime](https://developer.apple.com/documentation/metal/mtldrawable/presentedtime?language=objc)，相对于同一帧安排呈现前的主机时间，0 表示系统没有给出有效的呈现时刻，无法由此判断实体屏幕上的丢帧情况。`callback_ms` 记录收到呈现回调的时刻相对提交前的耗时。没有获得对应时间时记为 −1。虚拟显示的回调无法代替实体屏幕测量。正式对照完全关闭这些探针。

## 工作负载

`run.py` 从项目清单验证 Nikon D3S NEF、Canon EOS M50 CR3 的 SHA-256，准备图库后才开始计时。每轮新开进程，不清除系统文件缓存。先后顺序逐轮交换，避免某一版总是先跑。常规 `[perf]` 每版每项运行六次。

| 项目 | 输入与计时边界 |
| --- | --- |
| nav | 两张原片各复制 18 次，36 个不同的文件 ID。窗口初次选中第一张照片，目录扫描结束并提交画面后等一个 16.667 ms 间隔。发送方向键，序号、路径、机型、宽度和选中照片的缓存帧正确且已提交绘制后才继续。每 35 次反向，至多按 60 次/秒的目标节拍，共 140 次。 |
| decode | 按拍摄顺序对 36 份文件串行调用 `decode(Quality::Fast)`，包含读文件，不含窗口、预读和索引。 |
| raw | 20 个原片文件 ID 各有 500 个硬链接，检查 10,000 个路径。每条路径都重新读取相机元数据。 |
| jpeg | 10,000 个独立文件 ID，内容相同，来自校验过的 NEF 中的 87,245 字节内嵌 JPEG。 |

两个平铺目录各加 1,000 个无关文件和 4 个损坏文件。首次返回有效照片和完成最终排序分别计时。Windows 用 Folder / Jpeg 的 `scan` 路径，Mac 调用查看器的扫描函数并按同一排序规则整理。都不含用户界面绘制，也不使用持久化图片库。逐项核对路径集合、文件 ID 数和拒绝数。Mac 另测从单张照片进入含硬链接的目录和中途取消。RSS 为该测试进程的峰值，Windows 使用峰值工作集，含验证开销。这个指标不等于显存。

测量起点是向主线程发送方向键，终点是正确主图提交渲染。Windows 使用隐藏测试窗口的 `Launch::presented`，Mac 使用窗口实际提交 Metal 命令后的回调。正式计时包含调度等待，终点早于 GPU 完成与显示器刷新。两端窗口目标尺寸为 1366 × 768，界面部件、图像面积和图形后端存在差异。软件、虚拟和实体 GPU 的数字应分开解读。

## 核验与汇总

下载三个以 `perf-` 开头的 Actions 制品，分别解压到下列同名目录。制品保留 14 天，只含测试环境和 CSV。运行下列命令可逐轮复算分位数并校对原始值。最后可附加一份本机 Windows 翻片与解码测量目录。

```bash
python3 macos/perf/report.py results perf-arm64 perf-x86_64 perf-windows
```

每轮按排序后第 ⌈n × p⌉ 个观测取分位数。报告按六个轮次的中位数汇总，超过 16.667 ms 的次数按六轮求和。首段 `forward` 有 35 次，`return` 包含接下来的 105 次。查看 `trials.csv` 中每轮的峰值与总体用时，或在 `nav.csv` 和 `decode.csv` 中按操作序号复核延迟。

Mac 还记录快速预览和全尺寸预览的解码启动次数，以及初始照片就绪后 Metal 的提交总数。每轮日志中的 `Longest key` 给出最慢一次的方向键序号、主线程排队、事件处理、等待绘制和绘制提交耗时。日志用于定位停顿，计时边界与跨平台总延迟有少量差异。单次超出 5 秒或测试缺帧会令任务失败。

[Apple Silicon 首次翻片停顿复测](../../docs/benchmarks/macos-metal-startup/README.md) · [Windows 3.2.0 与首次 macOS 优化对照](../../docs/benchmarks/macos-3.2.0/README.md)

在 `[pace]` 的 Metal 诊断中，`trace/baseline/` 仍是 `fedbf29` 的原始记录，`normal` 统计有未完成命令时留给常规图层刷新的次数。两个版本的 `deferred` 都统计绘制队列满时登记通知的次数。当前版 `followed` 另计已有待刷新图层且有未完成命令时登记的补充通知。若 AppKit 先提交，这个请求随即失效。当前版 `trace/optimized/` 另存 `resumed`（通知通过主线程有效性检查后触发的重绘）、`coalesced`（上一份相同预览仍在执行时合并的重复请求）及 `confirmed`（确认成功后在提交起 100 毫秒内合并的一次迟到刷新）。`prioritized` 统计界面底图已有内容且预览回调已经入队时，让主图先提交的次数。适用于开始翻片后的 100 毫秒和 GPU 已完成、恢复通知等待主线程处理的时段。下一次界面绘制不再让行。上述累计值在后续绘制开始时采样，多次登记可合并为一次通知，较新提交会使旧通知失效。`busy_ms` 是从该编号首次登记重绘到驱动完成处理程序取出编号的时间，`dispatch_ms` 是其后排到主线程通知入口的时间，单位均为毫秒。两项仅统计当前提交前同一编号已送达的通知，均包含在按键等待中，不能把它们加到总延迟上，也不能把 `busy_ms` 解释成 GPU 执行时间。正式测试中的按键时钟不会在重试时重置，仍然以正确照片的实际提交为终点。

正式计时、诊断和不限速三种模式都分开统计重试原因。`empty_draws` 是未取得照片时进入绘制的次数，`surface_misses` 是 `currentDrawable` 返回空值的次数。当前版另记 `busy_draws`（队列满而退出）和 `wake_draws`（通过主线程检查并尝试恢复）。稳定翻片时，仅推迟过提交的满队列请求要交给 AppKit 刷新。稳定翻片中的单条在途命令不会额外登记通知。实际提交仍需经过同一绘制与正确性检查。两个固定基线缺少内部标记，对应字段记为 −1。每轮最慢按键 `phase_` 和前三键 `key1_` 至 `key3_` 分别记录 `empty`、`misses`、`missed_ms`、`busy`、`wakes`。首次队列满退出到对应按键收到第一次有效恢复通知的间隔记为 `wake_ms`，从该通知到最终绘制入口记为 `after_wake_ms`，包含可能的再次重试。两项单位为毫秒，计入 `retry_ms`。没有配对通知时两项都记为 −1。`missed_ms` 只累计此前取不到显示缓冲的时间，已包含在 `retry_ms` 内。队列满次数不能单独说明等待发生在 GPU 执行、驱动回调还是主线程调度阶段。

为了判断哪条路径实际取得重绘编号，三种测量模式都记录 4 个主线程累计值。`gpu_listeners` 为等待共享事件而注册监听的次数，`gpu_event_tickets` 和 `gpu_inline_tickets` 分别为异步共享事件和直接读取进度取得编号的次数。`driver_tickets` 为原驱动完成通知在主线程成功取出编号的次数。计数从进程开始到第 140 键提交，含首次显示，发生在窗口、选择等后续检查之前。固定对照不提供这些内部标记，值为 −1。正式计时在首次队列满和恢复时读取主机时钟，不额外注册回调或读取 GPU 时间戳。独立诊断的逐键列按每次进入绘制时采样，最后一键的直接读取可能晚于该次采样。

在 Apple Silicon 上，首图、开始翻片和有重叠的主图命令在绘制编码结束后调用 [encodeSignalEvent](https://developer.apple.com/documentation/metal/mtlcommandbuffer/encodesignalevent%28_%3Avalue%3A%29)。只有实际需要等待时才注册[主队列通知](https://developer.apple.com/documentation/metal/mtlsharedevent/notify%28_%3Aatvalue%3Ablock%3A%29)。恰有两条命令等待回调，且这对命令仍为最新时，GPU 执行到信号点即可提前取得一次提交机会。两条命令都带信号时使用较早的一条。稳定翻片时，单独一条命令不写信号，下一次重叠只使用最新的信号或原驱动回调。若读取一次 [signaledValue](https://developer.apple.com/documentation/metal/mtlsharedevent/signaledvalue) 时该信号已到，直接在当前绘制入口取走待绘制编号，无需再投递到主线程。不会提前复用纹理，不会等待事件。`immediate` 统计这种直接恢复的次数。独立诊断的 `signals`、`listening`、`signaled` 分别为写入信号、注册监听、共享事件先于 CPU 回调取走待绘制编号的累计次数。计数截至对应绘制入口。若由共享事件取走编号，`busy_ms` 包含事件送达主线程的耗时，`wake_gpu_ms` 与 `wake_lag_ms` 保持 −1。

当前版的独立诊断还记录触发重绘通知的最后一条命令。文件中的 `wake_gpu_ms` 表示该命令在 GPU 上的执行时间，包括登记等待之前可能已经执行的部分。`wake_lag_ms` 为 [GPU 结束时间](https://developer.apple.com/documentation/metal/mtlcommandbuffer/gpuendtime?language=objc) 到进入完成处理程序的时间，在回调入口读取 [CACurrentMediaTime](https://developer.apple.com/documentation/quartzcore/cacurrentmediatime%28%29)。无对应通知或驱动未返回有效时间时记为 −1。这些数值和已有等待时间相互重叠。没有额外的 GPU 等待、命令或轮询。正式测试仍关闭这些探针。

当前版的逐键诊断在 `levels` 列记录实际照片纹理的[缩略层数量](https://developer.apple.com/documentation/metal/mtltexturedescriptor/mipmaplevelcount?language=objc)，包括原图。Apple Silicon 快速预览在两个方向的缩小比例都不超过 8 倍时最多保留 5 级，供[线性层间采样](https://developer.apple.com/documentation/metal/mtlsamplermipfilter/linear?language=objc)使用，避免[生成](https://developer.apple.com/documentation/metal/mtlblitcommandencoder/generatemipmaps%28for%3A%29?language=objc)更小的层级。更大幅度的缩小或全尺寸图仍保留全部层级。原生 Metal 测试对同一组非二次幂尺寸像素逐字节比较完整与精简纹理，覆盖调色、平移、缩小窗口和已上传但尚未提交的图像。

`full_starts` 是该次连翻进程中实际启动全尺寸解码的次数。它和进程峰值内存 `peak_mib` 可用来检查某轮停顿时是否启动了大图解码。仅凭同轮出现两者不能推断因果关系。
