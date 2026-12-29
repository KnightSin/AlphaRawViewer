# AlphaRawViewer third-party notices

This software is based in part on the work of the Independent JPEG Group.

| Component | Use | Notices |
| --- | --- | --- |
| [LibRaw 202611 snapshot](https://www.libraw.org/) | Multi-brand RAW and DNG processing in the replaceable `libraw.dll` | [Copyright](licenses/libraw/COPYRIGHT), [CDDL 1.0](licenses/libraw/LICENSE.CDDL), [LGPL 2.1](licenses/libraw/LICENSE.LGPL) |
| [libjpeg-turbo 3.2.2](https://github.com/libjpeg-turbo/libjpeg-turbo/releases/tag/3.2.2) | SIMD JPEG decoding | [License](licenses/libjpeg-turbo/LICENSE.md), [IJG notice](licenses/libjpeg-turbo/README.ijg) |
| [Little CMS 2.17](https://github.com/mm2/Little-CMS/releases/tag/lcms2.17) | ICC conversion | [MIT license](licenses/lcms2/LICENSE) |
| [SQLite 3.55.0](https://sqlite.org/copyright.html) | Local index and metadata database | Public domain |
| Microsoft Visual C++ OpenMP runtime | `vcomp140.dll`, if present, supports multithreaded RAW development | Microsoft Visual Studio redistributable component |

LibRaw is distributed under the CDDL 1.0 option. The build script verifies the [upstream archive](https://codeload.github.com/LibRaw/LibRaw/zip/4d9bd21acdf328c23479d71417e74c61def00040). The portable package and Windows installer include the unmodified sources used to build the DLL in `licenses/libraw/LibRaw-202611-source.zip`. Compile the `src` C++ files except `*_ph.cpp`, include the root directory, define `WIN32` and `LIBRAW_BUILDLIB`, and link `ws2_32` as a 64-bit DLL. The supplied build uses the static MSVC runtime and enables OpenMP when its runtime is available. No additional LibRaw demosaic packs are included.

The Windows installer is built with [Inno Setup](https://jrsoftware.org/). All camera brands and product names belong to their respective owners. AlphaRawViewer is an independent viewer. Its simulated looks and bundled presets were developed for this project. They do not use proprietary camera vendor software.
