# Alpha RAW Viewer · macOS 看图预览版

本预览版基于 Windows 版 `v3.2.0`，在独立的 `macos` 分支开发。支持 macOS 15 及以上版本。Apple 芯片选择 `arm64`，Intel Mac 选择 `x86_64`。解压后，打开 **Alpha RAW Viewer.app**，或从 Finder 拖入一张照片或一个文件夹。应用已内置解码库，使用本地临时签名，尚未做 Developer ID 签名和 Apple 公证。系统可能会阻止首次启动。

## 缩略图网格和双图对比

工具栏中紧挨刷新按钮的三个图标分别对应 **网格 G、单张 E、双图对比 C**。例如，在网格中单击一张照片，按住 ⌘ 再点另外两张，按 C 进入对比。左图 X 是主照片，右图 Y 是候选照片。用 → 查看下一张候选，按 ↑ 把满意的候选移到左侧，再继续挑选。

| 在网格中 | 操作 |
| --- | --- |
| 选片 | 单击设为主照片，⌘ 点按增减选片，Shift 点按连续选择，⇧⌘ 点按追加一段。多选时主照片带蓝框和「主」标记 |
| 管理选区 | ⌘A 全选，⌘D 取消选择，⇧⌘D 只保留主照片。多选快捷键也可用 Ctrl 代替 ⌘ |
| 浏览 | 方向键按张或按行移动，Home / End 跳首尾，Page Up / Down 翻页。按住 Shift 可扩展或收缩选区 |
| 滚动与大小 | 滚轮、双指滚动或拖动右侧滚动条。按 + / −、按住 ⌘ 滚动滚轮或双指捏合调整缩略图大小 |
| 信息密度 | J 轮换纯图片、序号和文件名、详细参数。⇧⌘H 切换简洁显示。点击「详细参数」切换拍摄时间、快门、光圈和 ISO |
| 查看单张 | 双击缩略图，或按 E、回车、空格。D 打开当前照片并在可用时显影 RAW |

| 在双图对比中 | 操作 |
| --- | --- |
| 选择对比对象 | C 优先使用选区中的另一张，无多选时取下一张，末张取上一张。也可在网格或胶片带右键选择「与当前照片对比」 |
| 更换照片 | 蓝框为当前侧，另一侧固定。单击画面或按 Tab 改变当前侧，← / → 跳过固定照片。已选三张及以上时，方向键只在选区内换片 |
| 交换与晋升 | ↓ 或 S 交换左右，↑ 或「Y → X」把右图移到左侧并寻找下一张候选。只有两张照片时两者交换 |
| 对照细节 | 双击或 Z 在适应与 100% 间切换，滚轮或捏合缩放，放大后拖动。两边共享放大倍率和相对中心，适应时各自完整显示 |
| 退出对比 | E、回车、空格查看当前侧单张，G 或 Esc 返回网格 |

## 单张浏览

| 操作 | 鼠标、触控板与按键 |
| --- | --- |
| 打开文件夹 / 单张照片 | ⌘O / ⇧⌘O。打开单张后可继续浏览同一目录 |
| 上一张 / 下一张 | ← / →，可按住连翻。也可用 ↑ / ↓、画布两侧的箭头、横向滚动或 Shift + 滚轮 |
| 首张 / 末张，前后十张 | Home / End，Page Up / Page Down |
| 胶片带 | 点击缩略图选片，在胶片带上滚动只移动缩略图列表 |
| 适应与 100% 互切 | 双击画面中的细节、Z 或空格。100% 将一个原图像素映射到一个屏幕物理像素 |
| 放大、缩小、平移 | 在照片上滚轮或双指捏合，以指针为中心缩放。也可按 + / −，放大后拖动画面 |
| 恢复适应窗口 | ⌘0 或 Esc。常规窗口已适应时再按 Esc 返回网格 |
| 连续对比同一位置 | K 开关保留倍率与相对位置，默认切图恢复适应窗口 |
| 查看相机记录的焦点 | J 放大到焦点，再按恢复。需要照片含可读的焦点信息 |
| 机内预览 / RAW 显影 | D 切换。翻片先显示快速预览。普通选片停留约 70 毫秒，打开目录或快速连翻时停留约 180 毫秒，再请求全尺寸预览。主动放大可立即请求细节。缺少全尺寸预览时放大会自动显影 |
| 胶片带、信息栏、全屏 | B / I 分别切换，Tab 同时切换。F、回车或 ⌃⌘F 切换全屏，F5 刷新 |

AppKit 窗口用 Metal 绘制单张和左右两幅对比图。网格按需读取主照片、可见区域及上下各一行的缩略图，右栏显示主照片的信息。软件绘制时，右下角会标明当前绘制方式。窄窗口会自动隐藏右栏，矮窗口会隐藏胶片带。直方图基于当前预览采样，仅供参考。

本阶段只读浏览 RAW 与 JPEG，按文件分别显示同拍照片。暂未移植照片堆叠、多图筛选、评分、裁切、XMP 写入和导出。Windows 继续使用仓库根目录的 CMake 工程和 `tools/build.ps1`。

## 在 Mac 上构建和测试

在 macOS 上安装 Xcode、Python 3 和 CMake 3.24 或更新版本。Intel 机器另需新版 NASM（可用 `brew install nasm`）。在仓库根目录执行以下命令。首次构建会下载并校验与 3.2.0 相同的 LibRaw、Little CMS 和 libjpeg-turbo 源码。每个架构单独构建。

```bash
work=$(mktemp -d)
cmake -S macos -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DALPHA_SAMPLES="$work/samples"
cmake --build "$work/build" --parallel 3
ctest --test-dir "$work/build" --no-tests=error --output-on-failure -LE capture
bash macos/samples.sh "$work/samples"
ctest --test-dir "$work/build" --no-tests=error --output-on-failure -L capture
bash macos/package.sh "$work/build" "$work/preview.zip"
ditto -x -k "$work/preview.zip" "$work/preview"
mkdir -p "$work/ui"
"$work/preview/Alpha RAW Viewer.app/Contents/MacOS/Alpha RAW Viewer" --check-ui "$work/samples" "$work/ui"
```

省略 `-DALPHA_SAMPLES` 可只构建不依赖实拍原片的六项测试。窗口测试需要图形会话。使用空目录运行 samples.sh，顶层只有两张已校验的原片，gallery 子目录由这两张原片各复制 12 份组成。

## 验证范围

| 测试 | 覆盖范围 |
| --- | --- |
| `selection` | 复用 Windows 的选区用例，验证旋转、比例、拖拽和像素边界 |
| `platform` | Unicode 路径、EXIF 时间、文件版本、越界读取与文件变更 |
| `jpeg` | 现场生成 JPEG，验证 EXIF 转向、BGRA 通道、缩略图与截断文件拒绝 |
| `continuous` | 正反连续浏览 40 张不同尺寸的旋转 JPEG，逐张核对当前图像与胶片带范围 |
| `viewport` | Retina 像素比例、锚点放大、拖动边界和适应窗口 |
| `metal_pixels` | 离屏 Metal 绘制与回读，检查颜色、方向、裁边、缩放和清屏。无设备时明确跳过 |
| `navigation` | 快速往返、预读命中、避免旧帧、保留位置、显影和重新打开 |
| `grid_and_pair` | 用两个样片构造 10,000 个目录项，验证布局定位、排序后选区、按需加载、固定侧、交换与晋升 |
| `nikon_nef` | Nikon D3S 的 NEF 缩略图、快速预览和完整显影 |
| `canon_cr3` | Canon EOS M50 的 C-RAW 缩略图、快速预览和完整显影 |

相机样片从[公开清单](../tools/brand-samples.csv)按文件名选取并校验 SHA-256。两档机内预览与 [Windows 像素基准](../docs/benchmarks/brand-pixels-3.0.0.txt)比对 BGRA 像素的 SHA-256 摘要。完整显影检查尺寸、质量、像素范围和不透明度，要求 B、G、R 各通道均值相对 Windows 基准的绝对偏差均小于 0.01（8 位色阶）。同时记录完整像素摘要是否一致，均值通过不能证明每个像素相同。跨架构的显影结果可能存在舍入差异。本阶段未启用 OpenMP，不能用云端测试耗时推算实机性能。

## 云端构建

两个 macOS 构建工作流只在推送到 `macos` 时触发，复用[同一份构建脚本](../.github/workflows/macos-target.yml)。

- [macOS](../.github/workflows/macos.yml) 在 Intel Mac 上运行全部测试，同时交叉编译 arm64 并用 `lipo` 核对测试程序和 LibRaw 动态库的架构。
- [macOS Apple Silicon](../.github/workflows/macos-arm64.yml) 独立排队，在 ARM64 主机上原生编译和执行相同测试。交叉编译成功只能证明可以构建，原生运行结果请看这个工作流。

两个原生任务会校验应用签名与依赖，解压预览包并启动应用做窗口测试。窗口测试模拟键盘和鼠标操作，验证切图、取消旧扫描、网格多选、滚动定位和双图联动。报告保存 7 天，含 JUnit 和 8 张 PNG，覆盖单张、网格、双图、窄窗口和 100% 放大。有 Metal 设备时，双图两侧必须分别成功提交绘制帧。截图从同一 Metal 渲染流程回读图像，与 AppKit 窗口控件合成。预览 ZIP 保存 14 天。只使用上面两张公开样片，不上传 RAW 文件，也不创建正式 Release。

性能测试独立于常规功能检查。详见[基准与复现步骤](https://github.com/KnightSin/AlphaRawViewer/blob/macos/macos/perf/README.md)和[与 Windows 3.2.0 的对照报告](https://github.com/KnightSin/AlphaRawViewer/tree/macos/docs/benchmarks/macos-3.2.0)。
