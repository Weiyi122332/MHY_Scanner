# Third-party components

MHY_Scanner is derived from [DSVVA/MHY_Scanner](https://github.com/DSVVA/MHY_Scanner), revision ba2d569946884bd5556edafeee17868c417bfacd, and the local Python implementation. The original GPL-3.0 license is retained in LICENSE. Changes include the native port, current login and live-stream flows, configuration compatibility, tests and build tooling.

| Component | Version / source | License and attribution |
| --- | --- | --- |
| Qt Base (Core, Gui, Widgets, Network, Concurrent and test tooling) and Chinese translations | [Qt 6.8.3 source](https://github.com/qt/qtbase/tree/v6.8.3), [translations](https://github.com/qt/qttranslations/tree/v6.8.3) | The Qt Company and contributors; LGPL-3.0/GPL-3.0 options and applicable exceptions. Dynamically linked. License texts and the binary distribution's SPDX attribution manifest are included in licenses/Qt/. |
| OpenCV and opencv_contrib | [OpenCV 4.12.0](https://github.com/opencv/opencv/tree/4.12.0), [contrib 4.12.0](https://github.com/opencv/opencv_contrib/tree/4.12.0) | Apache-2.0. Static libraries; transitive component licenses are copied to licenses/OpenCV/. |
| WeChat QRCode implementation and models | [WeChatCV/opencv_3rdparty](https://github.com/WeChatCV/opencv_3rdparty/tree/wechat_qrcode), OpenCV contrib | Tencent / WeChat Computer Vision Team, Apache-2.0. Existing ScanModel files are preserved. |
| FFmpeg shared build | [autobuild-2026-11-15-12-40](https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/tag/autobuild-2026-11-15-12-40), FFmpeg g3d16b774d7 | GPL-3.0 build. FFmpeg-GPL.txt is copied from the binary archive; source/build recipes are linked from that release. |
| Microsoft WebView2 SDK and static loader | 1.0.3179.45, [NuGet package](https://www.nuget.org/packages/Microsoft.Web.WebView2/1.0.3179.45) | Microsoft license and notices are included in licenses/WebView2-*.txt. WebView2 Runtime is supplied by Microsoft separately. |
| nlohmann JSON | [v3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) | Niels Lohmann and contributors, MIT; license retained in 3rdparty/nlohmann/LICENSE.MIT. |
| QR Code generator | [Project Nayuki](https://github.com/nayuki/QR-Code-generator) | Copyright Project Nayuki, MIT; full license retained at the top of the vendored qrcodegen.cpp and qrcodegen.hpp and in licenses/QR-Code-generator-MIT.txt. |
| Microsoft Visual C++ Runtime | VS 2022 x64 redistributable DLLs | Microsoft Visual Studio redistributable terms. App-local DLLs copied by the build script. |

The dependency manifest pins download hashes or source commits. Rebuilding the application and replacing compatible Qt DLLs is supported by the included source and CMake/PowerShell scripts. Keep component license files with distributed binaries, and provide corresponding source and build information as required by the applicable licenses.

