# Alpha RAW Viewer

**面向索尼全系列相机的轻量、高性能 Windows RAW 选片软件。**

用方向键快速翻片，把连拍收成一组，挑两张同步放大看焦点，再批量打星、标色，逐张裁切。标记与裁切保存在同名 XMP 中，方便接着在 Lightroom Classic 里处理。

项目持续扩展对索尼 α 全画幅与 APS-C、NEX、ZV、Cyber-shot 和早期 A 卡口机型的支持。当前已检查 **104 款机型**的文件头，其中 **19 款**完成了整张 RAW 显影测试。请在[机型验证记录](docs/compatibility.md)中查看具体型号和测试范围。

**Windows 10 / 11 x64** · **v2.2.0** · 便携版 ZIP 约 2.95 MB · [操作手册](docs/guide.md) · [从源码构建](#从源码构建) · [反馈机型兼容问题](https://github.com/KnightSin/AlphaRawViewer/issues/new?template=camera-compatibility.md) · [MIT](LICENSE)

![Alpha RAW Viewer 双图对比。左侧固定组封面，右侧蓝框标出当前候选照片。](docs/images/compare.png)

## 相机支持

- **格式**　同一个应用读取 Sony ARW、SR2、SRF，也支持独立 JPEG 和同拍 JPEG。用 `Ctrl+F` 输入 `ILCE-7M5`、`A7M5`、`A7C2`、`A6700`、`NEX-5` 或 `RX100` 搜索机型。
- **预览**　优先用机内 JPEG 快速选片。A7CR、A1 等机身可直接读取全尺寸预览。只有小预览时，放大或进入裁切会自动显影，按 `D` 可手动切换。对焦位置和连拍信息取决于照片中实际保存的记录。
- **压缩模式**　已用 A7M5 的全画幅和 APS-C 样片测试压缩、压缩 HQ、无损压缩。仅凭压缩标签无法可靠区分普通与 HQ，界面统一显示「压缩」。
- **旧版用户**　设置和索引放在 `%LOCALAPPDATA%\AlphaRawViewer`，与 C2RawView 分开。已写入原片旁的 XMP 可以共用，旧目录中的分组、偏好和待写操作不会自动复制。

## 从一组连拍中选出一张

1. **打开照片**　把文件夹拖进窗口，或按 `Ctrl+O`。按 `Ctrl+Alt+Shift+F` 可在本机各盘查找 Sony RAW。缩略图取自机内 JPEG，放大时查看细节。
2. **收起相近的照片**　网格和胶片带共用连拍分组。点数字角标展开，右键可指定封面。可以调整自动分组间隔，也可以按住 `Ctrl` 多选后手动分组。配对的 RAW 和 JPEG 计作一张。
3. **比较细节**　右键选择「组内对比」，左侧固定封面，右侧用方向键换片。滚轮和拖动会让两张照片同步缩放、平移。`J` 放大到相机记录的对焦位置，清晰度由你判断。
4. **做出选择**　`P` 留用，`U` 清除旗标，`X` 排除。按 `1–5` 打星，`0` 清除星级。底部同时选「留用」和「无旗标」就能隐藏已排除的照片。排除不会删除文件。

## Lightroom Classic 键位

2.2 默认使用 [Lightroom Classic 的 Windows 选片快捷键](https://helpx.adobe.com/lightroom-classic/desktop/introduction-to-lightroom-classic/keyboard-shortcuts.html)。按 `Ctrl+/` 或 `F1` 打开快捷键表，左右键翻页。习惯旧键位时，可在帮助页切换回 Alpha 2.1，重启后仍然有效。

在网格挑出一组照片，按 `N` 并排查看。点击照片右下角的 × 将它移出选区，原文件保留。只剩两张时按 `C` 对比，按 `↓` 交换左右，按 `↑` 把候选图放到左侧继续比较。按 `E` 返回单张，按 `Esc` 返回网格。

![筛选视图中的五张照片。白框表示当前主照片，每张照片右下角都有移出选区按钮。](docs/images/survey.png)

- **连续选片**　按 `Caps Lock` 开启单张打标后自动前进。按住 `Shift` 可以临时反转这次操作。
- **快速收藏**　`B` 加入或移出收藏，`Ctrl+B` 查看当前来源中的收藏。收藏仅保存在本机。
- **专心看图**　`F` 全屏预览，`L` 依次调暗、熄灯、恢复。按 `Tab` 切换侧栏，`Shift+Tab` 切换所有面板。

## 多选和批量整理

在网格或胶片带里单击第一张，按住 `Shift` 单击最后一张可连选，用 `Ctrl` 单击可逐张增减。带「主」字的是主照片。单击已选照片可以切换主照片，保留其余选区。

- **网格**　旗标、星级和颜色会应用到全部所选 RAW。一次 `Ctrl+Z` 能还原每张照片原来的标记。
- **单张视图的胶片带**　默认只改主照片。点右侧「全部所选」即可一起打标，增减选区后会恢复「仅当前」。
- **移到新文件夹**　按 `Ctrl+Shift+N`，核对路径与文件数量后确认。移动范围始终以选区为准，包括所选 RAW 配对的 JPEG 和关联文件。折叠组中的隐藏照片留在原处。

![单张视图选中了三张照片。右侧的选片标记可在仅当前与全部所选之间切换。](docs/images/selection.png)

## 试试另一种构图

按 `R` 进入裁切，拖动圆柄让照片在水平框下旋转。框外减光，右侧直方图随选区更新。默认锁定 3:2，按 `O` 可切换三分线、黄金分割和网格。**松手即保存裁切**。只想临时看局部直方图，用 `Q` 框选，不写入 XMP。

![旋转裁切时照片转动，裁切框与三分线保持水平，框外区域减光。](docs/images/crop.png)

按 `H` 返回浏览。打开「裁切预览」只看裁切后的画面。关闭后，可在原图上的斜框与「拉直预览」中的水平框之间切换。

| 想做什么 | 快捷键 |
| --- | --- |
| 网格、单张、对比 | `G` / `E` / `C` |
| 比较指定的两张照片、切换操作对象 | `Ctrl` 单击第二张后按 `C` / 单击左图或右图 |
| 全选当前结果、全不选、只选主照片 | `Ctrl+A` / `Ctrl+D` / `Ctrl+Shift+D` |
| 组合照片、解除分组 | `Ctrl+G` / `Ctrl+Shift+G` |
| 设置红、黄、绿、蓝、紫标签，再按一次清除 | `6` / `7` / `8` / `9` / `V` |
| RAW 预览、切换同拍 RAW 与 JPEG | `D` / `Shift+空格` |
| 切图时保持放大位置、切换全图与局部直方图 | `K` / `Shift+H` |
| 胶片带、右侧栏、照片信息 | `F6` / `F8` / `I` |
| 筛选栏、暂停或恢复筛选 | `\` / `Ctrl+L` |
| 防误标、开关对焦框 | `Ctrl+Alt+L` / `Shift+J` |
| 浏览时切换裁切预览、显隐只读裁切框 | `O` / `Shift+O` |
| 后退、前进，包括切图和标记操作 | `Ctrl+Z` / `Ctrl+Shift+Z` |
| 载入 `.cube` LUT、查看快捷键 | `Ctrl+Alt+U` / `F1` |

## 哪些内容会写入磁盘

**RAW 和 JPEG 的照片内容保持只读。** 星级、颜色、旗标和正式裁切自动写入 RAW 旁的同名 `.xmp`。例如 `DSC02418.ARW` 对应 `DSC02418.xmp`。配对 JPEG 共用 RAW 的标记，独立 JPEG 只供浏览。创意外观属于近似模拟，预设与 LUT 只影响预览。

- **和 Lightroom Classic 配合**　先在 Lightroom 按 `Ctrl+S` 将元数据存储到文件，或等待自动写入结束。再用 Alpha RAW Viewer 选片。等 XMP 同步完成，回到 Lightroom 对已导入照片执行「元数据 → 从文件中读取元数据」。两者通过磁盘文件交换信息，Alpha RAW Viewer 不直接修改 Lightroom 目录。
- **保护已有编辑**　从文件读取前，先保存并备份 Lightroom 尚未写盘的修改。请把 XMP 和已有的 ACR 一起备份。旧版首次迁移标记也会写 XMP。不同渲染器、颜色标签集和镜头校正可能造成显示差异。
- **整理文件**　分组、折叠和指定封面不会移动原片。确认「新建文件夹并移动整组…」后，即使当前有筛选，整组原片、配对 JPEG 和关联文件也会一起移动。已导入 Lightroom 的照片可能需要重新定位。

更多细节见[操作手册与数据恢复](docs/guide.md)。

## 测试与样片

应用采用 C++20、Win32 和 Direct3D 11，另提供软件渲染。浏览大图时会使用内存和显存缓存解码结果。

| 12 个机型混合选片（v2.1.0） | 切图次数 | 中位耗时 | P95 | 测试记录 |
| --- | ---: | ---: | ---: | --- |
| 单张浏览 | 140 | 1.74 ms | 3.08 ms | [单张](docs/benchmarks/single-mixed.txt) |
| 并排对比 | 136 | 1.80 ms | 3.09 ms | [对比](docs/benchmarks/pair-mixed.txt) |

测试使用 36 个独立的 ARW、SR2 和 SRF 文件，在 1366 × 768 的隐藏窗口中运行。计时从发送按键到应用提交预览画面，包含首次经过照片和复访缓存的结果。文件头已预读，未计入显示器刷新与全分辨率 RAW 显影时间。两轮都没有漏片或乱序。实际耗时会随硬件、文件大小和缓存状态变化。

截图使用 [raw.pixls.us](https://raw.pixls.us/) 上的公开 A7C II 样片。多机型测试的编号、文件名和 SHA-256 记录在[样片清单](tools/sony-samples.csv)中。可查看[机型验证记录](docs/compatibility.md)、[逐张文件头检查](docs/benchmarks/sony-compatibility.csv)和[完整显影结果](docs/benchmarks/sony-development.txt)。相机样片不随应用分发。

## 从源码构建

请在 Windows x64 安装 Visual Studio 的「使用 C++ 的桌面开发」工作负载、Windows SDK（含 `fxc`）、CMake 3.24 或更新版本、Ninja、Git、PowerShell 和 `tar.exe`。首次构建会下载依赖并校验 SHA-256。在 PowerShell 中执行以下命令。

```powershell
git clone https://github.com/KnightSin/AlphaRawViewer.git
Set-Location AlphaRawViewer
.\tools\build.ps1
.\build\win64\AlphaRawViewer.exe
```

### 在本地运行测试和打包

不下载原片也能运行基础测试，包括兼容性表中全部机型的型号和扩展名筛选检查。

```powershell
.\tools\build.ps1 -Test
```

用 `-AllSony` 获取 30 份公开样片并校验 SHA-256，再运行完整测试。文件写入测试在临时目录中进行。可通过 `-BuildRoot` 指定构建缓存目录。

```powershell
.\tools\samples.ps1 -AllSony
.\tools\build.ps1 -Samples (Resolve-Path .\build) -Test
```

需要生成便携版或测量混合机型切图速度时，在获取样片后运行以下命令。

```powershell
.\tools\build.ps1 -Samples (Resolve-Path .\build) -Package
.\tools\check-release.ps1 -Sample .\build\8846.ARW
.\build\win64\c2_navigation_bench.exe .\build --mixed
.\build\win64\c2_navigation_bench.exe .\build --mixed --pair
```

生成中文离线安装程序需要带简体中文语言文件的 [Inno Setup 7](https://jrsoftware.org/inno-setup/downloads)。将 `ISCC.exe` 加入 PATH，或向 `-Iscc` 传入完整路径。

```powershell
.\tools\build.ps1 -Samples (Resolve-Path .\build) -Package -Iscc ISCC.exe
```

本地构建默认未签名。安装测试脚本 `tools/check-installer.ps1` 会临时注册卸载项和快捷方式，仅在无同名安装的测试账户中运行。

## 许可

项目代码采用 [MIT 许可证](LICENSE)。[第三方组件](docs/third-party.md)保留各自的许可。Alpha RAW Viewer 是独立项目，与 Sony 或 Adobe 没有隶属关系。
