# Alpha RAW Viewer 的 macOS 构建与测试

`macos` 分支基于 Windows 版 `v3.2.0`。当前里程碑在 macOS 上编译共享的 C++20 照片读取、解码和选区代码，生成用于 CTest 的命令行测试程序。AppKit 看图窗口、Metal 渲染、XMP 写入和正式安装包尚未接入。Windows 继续使用仓库根目录的 CMake 工程和 `tools/build.ps1`。

## 本机运行

在 macOS 上安装 Xcode 和 CMake 3.24 或更新版本。Intel 机器另需新版 NASM（可用 `brew install nasm`）。在仓库根目录执行以下命令。首次构建会下载并校验与 3.2.0 相同的 LibRaw、Little CMS 和 libjpeg-turbo 源码。每个架构单独构建。

```bash
work=$(mktemp -d)
cmake -S macos -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DALPHA_SAMPLES="$work/samples"
cmake --build "$work/build" --parallel 3
ctest --test-dir "$work/build" --no-tests=error --output-on-failure -LE capture
bash macos/samples.sh "$work/samples"
ctest --test-dir "$work/build" --no-tests=error --output-on-failure -L capture
```

省略 `-DALPHA_SAMPLES` 可只构建不依赖实拍原片的三项测试。需要测试原片时，可将该变量指向已校验的两个样片所在目录。

## 验证范围

| 测试 | 覆盖范围 |
| --- | --- |
| `selection` | 复用 Windows 的选区用例，验证旋转、比例、拖拽和像素边界 |
| `platform` | Unicode 路径、EXIF 时间、文件版本、越界读取与文件变更 |
| `jpeg` | 现场生成 JPEG，验证 EXIF 转向、BGRA 通道、缩略图与截断文件拒绝 |
| `nikon_nef` | Nikon D3S 的 NEF 缩略图、快速预览和完整显影 |
| `canon_cr3` | Canon EOS M50 的 C-RAW 缩略图、快速预览和完整显影 |

相机样片从[公开清单](../tools/brand-samples.csv)按文件名选取并校验 SHA-256。两档机内预览与 [Windows 像素基准](../docs/benchmarks/brand-pixels-3.0.0.txt)比对 BGRA 像素的 SHA-256 摘要。完整显影检查尺寸、质量、像素范围和不透明度，要求 B、G、R 各通道均值相对 Windows 基准的绝对偏差均小于 0.01（8 位色阶）。同时记录完整像素摘要是否一致，均值通过不能证明每个像素相同。跨架构的显影结果可能存在舍入差异。本阶段未启用 OpenMP，不能用云端测试耗时推算实机性能。

## 云端构建

两个工作流只在推送到 `macos` 时触发，复用[同一份构建脚本](../.github/workflows/macos-target.yml)。

- [macOS](../.github/workflows/macos.yml) 在 Intel Mac 上运行全部测试，同时交叉编译 arm64 并用 `lipo` 核对测试程序和 LibRaw 动态库的架构。
- [macOS Apple Silicon](../.github/workflows/macos-arm64.yml) 独立排队，在 ARM64 主机上原生编译和执行相同测试。交叉编译成功只能证明可以构建，原生运行结果请看这个工作流。

报告按架构保存 7 天，只包含 JUnit 测试结果。原片不上传，不使用本地的私有样片，不发布安装包。
