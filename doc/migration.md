# C++ 移植记录

## 基线与结构

- 上游：DSVVA/MHY_Scanner，提交 ba2d569946884bd5556edafeee17868c417bfacd。
- 行为基线：本地可用的 Python 版，包括修正后的登录接口、直播画质协商、CDN 探测、重连和 B 站持久登录态。
- src/Core：配置、Windows 加密、Qt HTTP、账号接口、直播解析、二维码、监视线程和延迟分析。
- src/UI：Qt Widgets 主窗口、账号登录及 WebView2 浏览器。
- src/CLI：原生命令行工具。
- tests/native_tests.cpp：离线回归；tests/data/qr 保留原来四款游戏的图片夹具。
- tools：PowerShell 构建、部署与测试。依赖检出/下载使用固定提交或 SHA256。
- upstream/ 是本机保留的原始 C++ 对照副本，已被 Git 忽略，不参与编译。

## 数据迁移

Python 的 Config 已复制到根目录 Config，userinfo.json 和 PlaybackSession.dat 在迁移后做过散列比对；userinfo.pre-cpp.json 是迁移前配置备份。程序继续读取原 JSON 字段，不重新创建账号。B 站缓存继续通过当前 Windows 用户的 DPAPI 解密。

QtWebEngine 的旧浏览器目录作为配置备份保留；WebView2 新建自己的子目录。解密出的 SESSDATA 可直接用于直播解析，所以无需先重新进行 B 站网页登录。

## 原项目失效逻辑的替换

- 账号扫码改用 passport createQRLogin/queryQRLoginStatus，并读取 tokens/user_info。
- 官服游戏登录使用 Python 版的 PandaScan → passport scanQRLogin/confirmQRLogin。
- 短信保留服务端返回的 action_type、RSA 手机号加密、DS 签名和 X-Rpc-Aigis 极验流程。
- B服保留 SDK 参数顺序与 combo HMAC 签名，移除模板中历史示例账号/密码字段。
- B 站解析补齐协议/编码参数、最高画质二次请求、过期 Cookie 匿名回退和 CDN 探测。
- 抖音 Cookie 改为运行时获取，保留两种流结构兼容。
- 网络、选流和解码异步运行；窗口关闭可取消请求，旧回调不再写入已销毁窗口。
- 直播中断会重新解析地址；通过 FFmpeg interrupt_callback 实现超时，避免从其他线程释放正在使用的解码器。

## 验证边界

移植前运行了 Python 离线测试作为基线。原生测试检查请求内容和回退路径，不向真实账号发送验证码或确认游戏登录。

已做实际 Windows 界面启动、WebView2 本地 HTML/消息桥、真实米哈游登录二维码创建、带已保存登录态的 B 站直播解析，以及 FFmpeg 视频解码检查。最终原生回归和便携部署检查结果记录在下面的验收记录中。

尚需实际场景验收：官服/渠道服真实游戏客户端的最后扫码确认、短信验证码、B服密码及极验风控流程、抖音真实开播房间。服务端可能随时改变接口行为。

## 验收记录（2026-11-16）

| 检查 | 结果 |
| --- | --- |
| Release x64 编译、测试及部署脚本 | 成功；Qt 6.8.3、OpenCV 4.12.0、FFmpeg N-128915-g3d16b774d7 |
| CTest native_core | 21 组回归全部通过，0 失败 |
| Windows 主窗口及四标签登录窗口 | 正常启动并检查截图；标准按钮已加载简体中文翻译 |
| WebView2 | 本地 HTML 渲染及 C++/JavaScript 消息桥成功 |
| 抓屏与二维码 | 主屏 3840×2160；四款游戏夹具使用 WeChat 模型解码成功，内置检测器回退测试通过 |
| 本地 FFmpeg 解码 | 测试视频解出 118 帧；监视线程实际处理最新画面并正常停止 |
| B 站真实直播解码 | 10 秒内解码 718 帧、识别线程处理 496 帧，重连次数 0 |
| B 站真实候选查询 | 返回 20 个候选，包含 FLV/HLS 及 150/250/400/10000 画质档位 |
| FLV/HLS 并行诊断 | 12 秒测量分别解码 662/752 帧，双向时间线计算成功 |
| 原账号只读校验 | 两个官服账号均返回“有效”；未执行游戏登录确认 |
| 数据迁移 | 账号字段、设置与加密登录态核对一致；保留迁移前配置备份 |
| Python 移除 | python/ 整个目录已删除，含虚拟环境、源码、测试和旧打包脚本 |
| 删除后独立运行 | 清除开发环境 PATH 后，自检、图片解码和原生 GUI 再次通过；程序与应用源码中无 Python 运行时或 .py/.pyd 文件 |

本机验证产物在 build/Testing/Temporary/LastTest.log、build/portable-smoke/ 及 build/smoke/；这些目录已忽略，不随源码提交。真实直播数字是当次测试结果，不是性能保证。

