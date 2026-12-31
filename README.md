# Alpha RAW Viewer

**一款轻量的 Windows 多品牌 RAW 选片软件。**

把不同相机的原片放在同一文件夹，用方向键快速翻片，收起连拍，挑两张同步放大看焦点，再批量打星、标色和裁切。程序按照片自动识别品牌，切换机身信息与外观面板。照片内容保持只读，标记和裁切保存到同名 XMP。

实拍验证覆盖 **15 个品牌、17 种 RAW 扩展名**。已用 **59 款机型的 77 份实拍原片**测试缩略图、快速预览和完整显影。另有 85 款索尼机型仅验证了文件头。具体型号、模式和尺寸见[机型验证记录](docs/compatibility.md)。

**Windows 10 / 11 x64** · 便携版 ZIP 约 3 MB · [操作手册](docs/guide.md) · [从源码构建](#从源码构建) · [反馈机型兼容问题](https://github.com/KnightSin/AlphaRawViewer/issues/new?template=camera-compatibility.md) · [MIT](LICENSE)

## 下载 v3.2.1

3.2.1 安装包、便携包与同名 `.sha256` 校验文件发布在 [GitHub 发布页](https://github.com/KnightSin/AlphaRawViewer/releases/tag/v3.2.1)。[官网下载区](https://www.letmeseesee.cn/alpharawviewer/#downloads)可作为常规下载入口。[维护日志](CHANGELOG.md)

| 版本 | 怎么选 | GitHub 下载 | 校验文件 |
| --- | --- | --- | --- |
| 安装版（Setup） | 从开始菜单启动，可在系统设置中卸载 | [安装程序 EXE](https://github.com/KnightSin/AlphaRawViewer/releases/download/v3.2.1/AlphaRawViewer-3.2.1-win-x64-Setup.exe) | [EXE 校验 (.sha256)](https://github.com/KnightSin/AlphaRawViewer/releases/download/v3.2.1/AlphaRawViewer-3.2.1-win-x64-Setup.exe.sha256) |
| 便携版（ZIP） | 完整解压后直接运行，无需安装 | [便携包 ZIP](https://github.com/KnightSin/AlphaRawViewer/releases/download/v3.2.1/AlphaRawViewer-3.2.1-win-x64.zip) | [ZIP 校验 (.sha256)](https://github.com/KnightSin/AlphaRawViewer/releases/download/v3.2.1/AlphaRawViewer-3.2.1-win-x64.zip.sha256) |

**升级方式**　升级前请先退出旧版，3.1.4 及更早版本需要手动升级一次。安装版运行安装程序，便携版解压到新目录，本地数据、标记和索引都会保留。两种版本共用当前 Windows 用户的本地数据。

**从 3.2.0 起**　按 `F10`，在「工具 → 检查更新」中获取官网发布的新版。安装版只下载安装程序，便携版只下载 ZIP。默认启动约 8 秒后在后台检查，每 24 小时最多自动检查一次，可关闭。日常选片无需联网。

应用内更新继续验证官网签名清单、文件大小和 SHA-256，GitHub 与官网的版本发布可能有时间差。EXE 尚未做 Windows 代码签名。[更新说明](docs/guide.md#检查更新) · [发布流程](docs/updates.md)

![Alpha RAW Viewer 双图对比。左侧固定组封面，右侧蓝框标出当前候选照片。](docs/images/compare.png)

## 相机支持

| 适配范围 | 文件格式 | 拍摄信息与预览 |
| --- | --- | --- |
| 索尼、尼康、佳能 | ARW、SR2、SRF、NEF、NRW、CR2、CR3 | 创意外观、优化校准、照片风格、压缩模式和对焦信息 |
| 富士 | RAF | X-Trans 与 Bayer、胶片模拟、有效画幅和对焦位置 |
| 松下 | RW2 | 照片格调、镜头和对焦记录 |
| 理光 | DNG | GR 影像控制、对焦框、Snap 和单色显影 |
| 徕卡 | DNG、RWL | 多级预览、单色显影和徕卡色彩面板 |
| 影石 | DNG | ONE RS、X4 双鱼眼原片，Ace Pro 2 单幅原片，无内嵌图时自动生成预览 |
| 哈苏、飞思、大疆、OM System、宾得、三星、苹果 | 3FR、FFF、IIQ、DNG、ORF、PEF、SRW | 通用外观、基础浏览、显影、选片、打星与标色 |

- **自动识别**　DNG 依照文件中的相机信息选择面板。用 `Ctrl+F` 可搜索 `A7M5`、`Z6III`、`R5 II`、`X-T4`、`LUMIX`、`GR III`、`DJI` 或 `影石`。七个重点品牌各有 10 种近似模拟。可用的对焦点和拍摄信息取决于机身记录。
- **快速浏览**　优先读取机内 JPEG 或 RGB 位图，只有微型预览或无法使用内嵌图时，部分机型会从 RAW 生成快速预览。放大或裁切时按需显影，也可按 `D` 主动切换。超高像素原片和没有可用 JPEG 的 CR3 首次加载可能较慢。
- **兼容范围**　通用支持限于解码器能读取的静态原片。[影石三款机型的实拍验证](docs/compatibility.md#影石静态-dng)覆盖浏览、显影、对比、选片与打星。保留相机的原始布局，不处理 INSP、INSV、全景拼接和 PureShot 合成。DNG 只使用外部同名 XMP。
- **升级**　从 3.1.0 升级时沿用原索引，首次全盘搜索时补读缺少拍摄参数的影石记录。从 2.x 或 3.0 升级时，保留标记、分组和偏好，首次全盘搜索会另建多品牌索引。配置和索引保存在 `%LOCALAPPDATA%\AlphaRawViewer`。已写入原片旁的 XMP 可以共用，旧项目 C2RawView 中的分组、偏好和待写操作不会自动复制。

## 从一组连拍中选出一张

1. **打开照片**　把文件夹拖进窗口，或按 `Ctrl+O`。默认只扫描当前层。要浏览下级目录，点击顶栏的文件夹名，开启「包含子文件夹」。按 `Ctrl+Alt+Shift+F` 可在本机各盘查找支持的 RAW。缩略图优先取自机内预览，放大时查看细节。
2. **收起相近的照片**　网格和胶片带共用连拍分组。相邻组的数字角标用深浅两种蓝色交替显示，点角标展开，右键可指定封面。可以调整自动分组间隔，也可以按住 `Ctrl` 多选后手动分组。配对的 RAW 和 JPEG 计作一张。
3. **比较细节**　右键选择「组内对比」，左侧固定封面，右侧用方向键换片。滚轮和拖动会让两张照片同步缩放、平移，单击鼠标中键可让两侧一起恢复适应窗口并居中。单张浏览时，切图默认保留缩放倍率和图中相对位置，按 `K` 关闭，再按一次开启。按住中键拖动可临时平移放大画面。单张查看时按 `J` 放大到相机记录的对焦位置，再按一次返回原视图，对比时按 `J` 也可快速跳到对焦点，清晰度由你判断。
4. **做出选择**　`P` 留用，`U` 清除旗标，`X` 排除。按 `1–5` 打星，`0` 清除星级。底部同时选「留用」和「无旗标」就能隐藏已排除的照片。排除不会删除文件。

## Lightroom Classic 键位

从 2.2 起默认使用 [Lightroom Classic 的 Windows 选片快捷键](https://helpx.adobe.com/lightroom-classic/desktop/introduction-to-lightroom-classic/keyboard-shortcuts.html)。按 `Ctrl+/` 或 `F1` 打开快捷键表，左右键翻页。习惯旧键位时，可在帮助页切换回 Alpha 2.1，重启后仍然有效。

在网格挑出一组照片，按 `N` 并排查看。点击照片右下角的 × 将它移出选区，原文件保留。只剩两张时按 `C` 对比，按 `↓` 交换左右，按 `↑` 把候选图放到左侧继续比较。按 `E` 返回单张，按 `Esc` 返回网格。

![筛选视图中的五张照片。白框表示当前主照片，每张照片右下角都有移出选区按钮。](docs/images/survey.png)

- **连续选片**　按 `Caps Lock` 开启单张打标后自动前进。按住 `Shift` 可以临时反转这次操作。
- **网格详细参数**　打开顶栏的「详细参数」，在缩略图下查看拍摄日期、精确到秒的时间、快门、光圈和 ISO。在 Classic 键位的网格中按 `J` 可轮换三种网格样式。
- **专心看图**　`F` 全屏预览，`L` 依次调暗、熄灯、恢复。按 `Tab` 切换侧栏，`Shift+Tab` 切换所有面板。

![网格详细参数视图。相邻两组用深浅蓝色角标交替区分，缩略图下方显示精确到秒的拍摄时间与曝光参数。](docs/images/grid-details.png)

## 多选和批量整理

在网格或胶片带里单击第一张，按住 `Shift` 单击最后一张可连选，用 `Ctrl` 单击可逐张增减。带「主」字的是主照片。单击已选照片可以切换主照片，保留其余选区。

- **网格**　旗标、星级和颜色会应用到全部所选 RAW。一次 `Ctrl+Z` 能还原每张照片原来的标记。
- **单张视图的胶片带**　默认只改主照片。点右侧「全部所选」即可一起打标，增减选区后会恢复「仅当前」。
- **移动照片**　右键折叠组默认选择「整组照片」，展开后右键单张默认选择「仅当前照片」。可先切换范围，再选新文件夹或同一磁盘卷的已有文件夹。多选时只移动所选照片及关联文件。按 `Ctrl+Shift+N` 可直接新建文件夹，按 `Tab` 采用推荐名，也可自己输入名称。核对张数和路径后点击确认。

![单张视图选中了三张照片。右侧的选片标记可在仅当前与全部所选之间切换。](docs/images/selection.png)

## 试试另一种构图

按 `R` 进入裁切，拖动圆柄让照片在水平框下旋转。框外减光，右侧直方图随选区更新。默认锁定 3:2，按 `O` 可切换三分线、黄金分割和网格。**松手自动提交裁切到 XMP**，点击「保存裁切」或按 `Enter` 保存裁切并退出回到浏览。只想临时看局部直方图，用 `Q` 框选，不写入磁盘。没有裁切框或临时选框时，局部直方图和 `Shift+H` 切换保持禁用。

![旋转裁切时照片转动，裁切框与三分线保持水平，框外区域减光。](docs/images/crop.png)

也可以再按 `R`、`Esc` 或 `H` 返回浏览。打开「裁切预览」只看裁切后的画面。关闭后，可在原图上的斜框与「拉直预览」中的水平框之间切换。

| 想做什么 | 快捷键 |
| --- | --- |
| 网格、单张、对比 | `G` / `E` / `C` |
| 比较指定的两张照片、切换操作对象 | `Ctrl` 单击第二张后按 `C` / 单击左图或右图 |
| 全选当前结果、全不选、只选主照片 | `Ctrl+A` / `Ctrl+D` / `Ctrl+Shift+D` |
| 组合照片、解除分组 | `Ctrl+G` / `Ctrl+Shift+G` |
| 设置红、黄、绿、蓝、紫标签，再按一次清除 | `6` / `7` / `8` / `9` / `V` |
| RAW 预览、切换同拍 RAW 与 JPEG | `D` / `Shift+空格` |
| 切换是否保留缩放与位置、有选框时切换全图与局部直方图 | `K` / `Shift+H` |
| 恢复适应窗口并居中（双图同步复位）、临时平移放大画面 | 单击中键 / 按住中键拖动 |
| 胶片带、右侧栏、照片信息 | `F6` / `F8` / `I` |
| 筛选栏、暂停或恢复筛选 | `\` / `Ctrl+L` |
| 单张查看焦点（再按返回）、Classic 网格轮换样式 | `J` |
| 防误标、开关对焦框 | `Ctrl+Alt+L` / `Shift+J` |
| 浏览时切换裁切预览、显隐只读裁切框 | `O` / `Shift+O` |
| 保存裁切并退出、打开主菜单 | `Enter` / `F10` |
| 后退、前进，包括切图和标记操作 | `Ctrl+Z` / `Ctrl+Shift+Z` |
| 载入 `.cube` LUT、查看快捷键 | `Ctrl+Alt+U` / `F1` |

## 哪些内容会写入磁盘

**RAW 和 JPEG 的照片内容保持只读。** 星级、颜色、旗标和正式裁切自动写入 RAW 旁的同名 `.xmp`。例如 `DSC02418.ARW` 对应 `DSC02418.xmp`。配对 JPEG 共用 RAW 的标记，独立 JPEG 只供浏览。创意外观属于近似模拟，预设与 LUT 只影响预览。

- **DNG**　程序不读写 DNG 内嵌的 XMP。请同时保留同名 `.xmp` 文件。[Lightroom Classic 通常将 DNG 元数据写在文件内部](https://helpx.adobe.com/lightroom-classic/help/metadata-basics-actions.html)，标记和裁切可能无法通过旁车文件同步。
- **其他使用外部 XMP 的 RAW**　先在 Lightroom 按 `Ctrl+S` 将元数据存储到文件，或等待自动写入结束。再用 Alpha RAW Viewer 选片。等 XMP 同步完成，回到 Lightroom 对已导入照片执行「元数据 → 从文件中读取元数据」。两者通过磁盘文件交换信息，Alpha RAW Viewer 不直接修改 Lightroom 目录。
- **保护已有编辑**　从文件读取前，先保存并备份 Lightroom 尚未写盘的修改。请把 XMP 和已有的 ACR 一起备份。旧版首次迁移标记也会写 XMP。不同渲染器、颜色标签集和镜头校正可能造成显示差异。
- **整理文件**　分组、折叠和指定封面不会移动原片。选择「整组照片」并确认后，即使当前有筛选，整组原片、配对 JPEG 和关联文件也会一起移动。已导入 Lightroom 的照片可能需要重新定位。

更多细节见[操作手册与数据恢复](docs/guide.md)。

## 测试与样片

应用采用 C++20、Win32 和 Direct3D 11，另提供软件渲染。浏览大图时会使用内存和显存缓存解码结果。

3.2.1 连续翻图时优先显示快速预览和已有高清缓存，停下后再补齐完整细节。放大查看或处于 RAW 预览时，长按左右方向键翻图，松开时立即请求高清细节。切换外观模拟时，立即请求 RAW 显影。

显卡和驱动支持时，程序会在后台上传大图，按需腾出显存。交换对比照片时可以复用已上传的图像。显存不足或使用软件渲染时，沿用常规加载方式。开启详细参数后，滚动网格更顺畅，旋转大图更快，十万级目录的筛选、连拍分组与倒序响应也更轻快，减少后台检查 XMP 带来的卡顿。

3.2.1 已通过 26 项发布版回归测试和 13 项 AddressSanitizer 内存安全专项。在隔离环境中，从 3.2.0 升级到 3.2.1 后，15 个安装文件逐一核对无误。便携版通过硬件加速和软件渲染两种模式的自检。

同机开发预览版对照中，每版各测 4,044 次切图，按键到可浏览画面提交超过 16.67 毫秒的次数从 105 次降至 0 次。3.2.1 发布前另测 12 个场景，2,005 次切图中有 1 次超过该阈值。该计时不含完整显影和屏幕刷新，少数场景停下后等待完整细节的时间略长。实际表现受原片规格和本机显卡、硬盘等硬件影响，详见[开发预览版性能测试与 3.2.1 复测](docs/benchmarks/performance-preview-3.2.0.md)。

3.1.4 发布前已通过 25 项回归测试，74 张公开样片的 222 份解码结果和 80 张外观表与基准一致。批量移动与撤销在 NTFS 上使用 424 个模拟 RAW 稀疏文件和 424 个 XMP 通过验证，文件 ID 变化为模拟测试，尚未在 exFAT 实盘上验证。

3.1.2 首发缓存策略与 3.1.1 的同机对照中，连续浏览 240 次时，进程工作集峰值从 11.10 GiB 降至 1.99 GiB。千张图库停留 15 秒后，工作集从 8.11 GiB 降至 1.45 GiB。首次可见画面的 P95 从 11.49 ms 降至 4.32 ms，4K 双图往返的 P95 从 3.17 ms 升至 3.42 ms。测试使用有重复内容的样片副本，实际表现取决于照片、硬件与后台负载。

重发版修正了当前照片和参考图可能被提前回收的问题，减少了重复解码。[缓存测试记录](docs/benchmarks/cache-reclamation.md)分别列出首发前的大图库对照和重发版的限额复测，包含 CPU、内存、显存、切换延迟和内存访问检查结果。重发版未重跑大图库压测。

历史报告包括 [3.1.1 影石 DNG 与切图测试](docs/benchmarks/3.1.1.md)、[3.1.0 多品牌测试](docs/benchmarks/3.1.0.md)和 [3.0.0 三品牌测试](docs/benchmarks/3.0.0.md)。

[影石样片清单](tools/insta360-samples.csv)列出文件名、校验值和原作者的分享页。这三份文件仅在本机查看和验证，程序和脚本均不分发。

3.1.0 新增的 [26 份样片](tools/extended-samples.csv)来自 [RawDB](https://rawdb.dnglab.org/) 和 [RevelRAW](https://github.com/tellodaniel/revelraw-sample-raw-files/releases)。[逐张显影结果](docs/benchmarks/extended-development.txt)列出格式、预览及显影尺寸。

截图使用 [raw.pixls.us](https://raw.pixls.us/) 上的公开 A7C II 样片。多机型测试的编号、文件名和 SHA-256 记录在[样片清单](tools/sony-samples.csv)中。可查看[机型验证记录](docs/compatibility.md)、[逐张文件头检查](docs/benchmarks/sony-compatibility.csv)、[索尼显影结果](docs/benchmarks/sony-development.txt)和[尼康与佳能显影结果](docs/benchmarks/brand-development.txt)。尼康和佳能的[样片清单](tools/brand-samples.csv)记录了原始链接与校验值，来源为 [RevelRAW 样片库](https://github.com/tellodaniel/revelraw-sample-raw-files/releases)、[RawPy](https://github.com/letmaik/rawpy/tree/main/test) 和 [Canon CR3 样片](https://github.com/lclevy/canon_cr3/tree/master/samples)。相机样片不随应用分发。

## 从源码构建

请在 Windows x64 安装 Visual Studio 的「使用 C++ 的桌面开发」工作负载、Windows SDK（含 `fxc`）、CMake 3.24 或更新版本、Ninja、Git、PowerShell 和 `tar.exe`。首次构建会下载依赖并校验 SHA-256。在 PowerShell 中执行以下命令。

```powershell
git clone https://github.com/KnightSin/AlphaRawViewer.git
Set-Location AlphaRawViewer
.\tools\build.ps1
.\build\win64\AlphaRawViewer.exe
```

### 在本地运行测试和打包

不下载原片也能运行基础测试，覆盖索尼型号筛选、多品牌格式和 DNG 机身识别、对焦记录解析和外观切换。

```powershell
.\tools\build.ps1 -Test
```

完成构建后，用 Windows x64 版 Python 运行[限额复测工具](tools/check-cache.py)，可用自动生成的小图检查 8 轮缓存回收。工具会显示结果目录，并记录进程和整机 CPU、工作集、私有提交及系统剩余提交额度。内存限制只对测试进程生效。

```powershell
python .\tools\check-cache.py .\build\win64
```

用 `-Extended` 获取 74 份公开样片并校验 SHA-256。影石实拍测试使用另行准备的三份 DNG，按来源页的使用范围获取后放入 `build\insta360`，保留文件名。脚本只核验这些本地文件，三份齐全时构建会启用 `insta360_cameras`。在同一目录放入同拍的 `IMG_20240902_172656_049.jpg`，还能复测 Ace Pro 2 的 RAW / JPEG 切换。只取原三品牌的 48 份样片可用 `-AllBrands`，只取索尼的 30 份可用 `-AllSony`。文件写入测试在临时目录中进行。可通过 `-BuildRoot` 指定构建缓存目录。

```powershell
.\tools\samples.ps1 -Extended
.\tools\build.ps1 -Samples (Resolve-Path .\build) -Test
.\build\win64\sony_tests.exe --all-pixels .\build .\docs\benchmarks
```

`--all-pixels` 对照 74 份原有样片和 80 张外观查找表，独立于影石样片测试。更换编译器、解码器或浮点配置可能改变像素哈希。

需要生成便携版或测量混合机型切图速度时，在获取样片后运行以下命令。

```powershell
.\tools\build.ps1 -Samples (Resolve-Path .\build) -Package
.\tools\check-release.ps1 -Sample .\build\8846.ARW
.\build\win64\c2_navigation_bench.exe .\build --mixed
.\build\win64\c2_navigation_bench.exe .\build --mixed --pair
.\build\win64\c2_navigation_bench.exe .\build --brands
.\build\win64\c2_navigation_bench.exe .\build --brands --pair
.\build\win64\c2_navigation_bench.exe .\build --extended
.\build\win64\c2_navigation_bench.exe .\build --extended --pair
```

生成中文离线安装程序需要带简体中文语言文件的 [Inno Setup 7](https://jrsoftware.org/inno-setup/downloads)。将 `ISCC.exe` 加入 PATH，或向 `-Iscc` 传入完整路径。

```powershell
.\tools\build.ps1 -Samples (Resolve-Path .\build) -Package -Iscc ISCC.exe
```

本地构建默认未签名。安装测试脚本 `tools/check-installer.ps1` 会临时注册卸载项和快捷方式，仅在无同名安装的测试账户中运行。

## 许可

项目代码采用 [MIT 许可证](LICENSE)。[第三方组件](docs/third-party.md)保留各自的许可。Alpha RAW Viewer 是独立项目，与各相机厂商或 Adobe 没有隶属关系。
