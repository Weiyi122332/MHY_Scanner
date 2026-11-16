# MHY_Scanner — C++ 原生版

基于 [DSVVA/MHY_Scanner](https://github.com/DSVVA/MHY_Scanner)，把本地可用的 Python 版本移植回 **C++20 / Qt 6**。当前版本为 2.0.0，运行和构建均不需要 Python。

## 运行

从 GitHub 首次克隆时，请先按下方“从源码构建”运行 **build.bat**，生成 app/。源码仓库不包含编译产物、下载的依赖和个人 Config/。

双击项目根目录的 **run.bat**，或打开 **app/MHY_Scanner.exe**。请保留整个 app 目录。

- 系统：Windows 10/11 x64。
- 图形界面、网络、二维码识别与视频解码所需 DLL 已随 app 部署。
- 极验验证码和 B 站网页登录使用系统的 [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/)。若组件未安装，窗口会提示；安装后重开该窗口即可。
- 原有账号、默认账号、自动化选项、直播间历史和 B 站直播登录态保留在根目录 **Config/**。迁移前账号配置备份为 **Config/userinfo.pre-cpp.json**。

从根目录运行自检：

~~~powershell
.\selftest.bat
# 或
.\app\MHY_Scanner-cli.exe selftest
~~~

### 使用

1. “账号管理 → 添加账号”支持米游社扫码、短信、Cookie 和崩坏3 B服账号密码。
2. 选择账号，点击“监视屏幕”或填写直播间并点击“监视直播间”。
3. 默认由确认弹窗完成第二阶段登录；启用“自动二次确认”后自动确认。
4. 双击备注可编辑；右键官服账号可复制 Cookie；菜单可设置默认账号。
5. “账号管理 → B 站直播登录”保存用于获取直播画质的 SESSDATA，与游戏账号分别管理。

支持官服崩坏3、原神、星穹铁道、绝区零，以及崩坏3 B服。直播支持 B 站与抖音。

## 移植内容

| 功能 | 原生实现 |
| --- | --- |
| 游戏扫码登录 | 保留 Python 已修正的 PandaScan → passport scan/confirm 两阶段流程 |
| 扫码网络预热 | 官服监视时独立线程预热并复用 api-sdk 连接；Passport 保持独立连接，测试结果见直播诊断记录 |
| 添加账号 | 新 passport 登录二维码、短信 action_type 与极验、Cookie、B服 RSA 登录 |
| 二维码识别 | OpenCV 4.12 WeChatQRCode 模型；模型不可用时回退内置检测器 |
| 屏幕识别 | Windows GDI 抓取主屏，约每 200ms 处理一次 |
| 直播解码 | FFmpeg 原生库；解码和识别分线程，只保留最新画面 |
| 直播重连 | 重新解析带签名地址，最多 10 次，2/4/8/16/32/60 秒退避；读流超时与 20 秒无帧检测 |
| B 站选流 | 两阶段最高画质协商，FLV 优先、直连 CDN 优先，同等级候选节点首字节测速 |
| 抖音选流 | 运行时获取 Cookie，兼容两种 stream_data 字段及旧 flv_pull_url |
| 账号管理 | 启动校验、备注、默认账号、历史 5 条、自动监视/确认/退出 |
| 配置保存 | 兼容 Python JSON 结构，原子写入，损坏文件先备份再由用户重置 |
| B 站登录态 | Windows DPAPI 加密，兼容 Python 保存的 PlaybackSession.dat |
| 诊断工具 | 原生命令行自检、图片编码/解码、直播解析、解码检查、延迟测量 |

浏览器改用原项目采用的 WebView2；不再附带 PySide6/QtWebEngine、Python 虚拟环境或 PyInstaller。

## 命令行

以下命令在项目根目录执行：

~~~powershell
.\app\MHY_Scanner-cli.exe selftest
.\app\MHY_Scanner-cli.exe accounts
.\app\MHY_Scanner-cli.exe check-accounts
.\app\MHY_Scanner-cli.exe decode screenshot.png
.\app\MHY_Scanner-cli.exe capture screenshot.png
.\app\MHY_Scanner-cli.exe encode "https://example.com" qr.png
.\app\MHY_Scanner-cli.exe live-info 6 --no-probe
.\app\MHY_Scanner-cli.exe live-info 123 --platform douyin
.\app\MHY_Scanner-cli.exe login-qrcode --save qr.png --polls 30
.\app\MHY_Scanner-cli.exe monitor-file video.mp4 --seconds 5
.\app\MHY_Scanner-cli.exe monitor-live 6 --seconds 10 --no-probe
~~~

monitor-file / monitor-live 仅检查解码和识别，不使用游戏账号执行扫码登录。
login-qrcode 只有在用户用手机扫码确认后才写入账号；默认 polls=0，仅生成二维码。
live-info 会输出带有效期签名的流地址；日志不会记录 Cookie、SToken 或完整流地址。

直播诊断已合并为原生子命令，详见 [直播诊断](doc/live-diagnostics.md)：

~~~powershell
.\app\MHY_Scanner-cli.exe live-probe 6
.\app\MHY_Scanner-cli.exe latency-measure 6 --qn 10000 --seconds 10 --repeats 3
.\app\MHY_Scanner-cli.exe latency-offset 6 --seconds 24 --json offset.json
.\app\MHY_Scanner-cli.exe latency-anchors 6 --seconds 15
~~~

## 从源码构建

安装 Git、Visual Studio 2022 Build Tools 的“使用 C++ 的桌面开发”（MSVC、Windows SDK、CMake），然后运行：

~~~powershell
.\build.bat
~~~

脚本会下载并校验固定版本的 Qt、WebView2 SDK 和 FFmpeg，检出固定提交的 OpenCV/contrib，构建、运行离线测试并部署到 app/。第一次需要下载和编译 OpenCV，耗时较长；之后复用 .deps/。

依赖版本和 SHA256 位于 [tools/dependencies.json](tools/dependencies.json)。项目源代码及依赖均在本目录，不改系统 PATH，也不安装全局 Python 包。

~~~powershell
# 单独准备依赖
powershell -NoProfile -ExecutionPolicy Bypass -File tools/setup-dependencies.ps1

# 重新构建及部署（默认运行测试）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1

# 已编译后仅运行测试
.\run_tests.bat
~~~

## 路径与数据

路径优先级：MHY_SCANNER_HOME 环境变量 → app 的父目录（存在 Config/userinfo.json 时）→ exe 所在目录。
从 run.bat 启动时固定使用项目根目录。ScanModel 优先从应用根目录读取，其次从 exe 目录读取。

Config/userinfo.json 延续原格式，包含账号凭据，不应提交或分享。
B 站直播登录态使用当前 Windows 用户的 DPAPI 加密，换电脑或换 Windows 用户后需要重新网页登录。
分发程序时只复制 app/，不要附带个人 Config/；若曾把 app 单独运行到其他位置，也需检查那里生成的 Config/。

可选环境变量：

| 变量 | 作用 |
| --- | --- |
| MHY_SCANNER_HOME | 指定配置、日志和模型的根目录 |
| MHY_SCANNER_BILI_COOKIE | B 站直播 Cookie；已保存且有效的登录态优先 |
| MHY_SCANNER_DOUYIN_COOKIE | 覆盖运行时获取的抖音 Cookie |
| MHY_SCANNER_CDN_PROBE | 0/false/off 关闭测速，1/true/on 开启 |

网络主要访问米哈游、米游社、B 站、抖音及对应 CDN；极验窗口加载 geetest.com。
崩坏3 B服确认保留了两个旧实现都使用的公共 dispatch 地址 api.v6qbb.cloud/get_bh3_bilibili_oa，该请求不携带账号凭据。此第三方接口不可用时，B服确认会失败。

## 验证与限制

离线回归覆盖加密、接口请求、二维码路由、配置迁移、选流、重连取消、DPAPI 和延迟计算；界面和 WebView2 另有实际启动检查。具体记录见 [移植与验证记录](doc/migration.md)。

真实游戏客户端的扫码确认、短信验证码以及 B服密码/极验需要用户的实际登录场景。自动测试不会发送短信或替用户确认游戏登录。服务端接口今后仍可能变化。

代码沿用原项目 GPL-3.0，依赖许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
