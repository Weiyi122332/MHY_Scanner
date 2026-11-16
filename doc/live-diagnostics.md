# 原生直播诊断

原 Python tools 中的选流列表、延迟测量和时间线对比已合并到 MHY_Scanner-cli.exe。它们只读取直播和计算指标，不执行账号扫码登录。

## 命令映射

| 原工具 | 原生入口 |
| --- | --- |
| live_latency_probe.py probe | live-probe |
| live_latency_probe.py measure / latency_factors.py | latency-measure（latency-factors 为别名） |
| latency_offset.py | latency-offset |
| latency_anchors.py | latency-anchors |
| latency_capture.py | measure-file / capture；视频时间线计算在原生核心中 |
| make_qr_fixtures.py | encode |
| http_bridge.py | 已由 FFmpeg 原生 HTTPS 解码取代，无需启动本地代理 |

~~~powershell
.\app\MHY_Scanner-cli.exe live-probe 6 --qn 10000
.\app\MHY_Scanner-cli.exe latency-measure 6 --qn 10000 --seconds 10 --limit 8 --repeats 3 --json measurement.json
.\app\MHY_Scanner-cli.exe latency-offset 6 --seconds 24 --json offset.json
.\app\MHY_Scanner-cli.exe latency-anchors 6 --seconds 15
.\app\MHY_Scanner-cli.exe measure-file sample.mp4 --seconds 5
~~~

默认使用已保存的 B 站直播登录态，也接受 --cookie-file 本地文件覆盖；带 BOM 的 UTF-8 文件可用。--qn 0 使用自动最高画质协商；指定非零值请求该档位，结果中的 qn 是服务端实际返回值。

live-probe 默认不输出签名流地址，加 --include-urls 可输出。命令支持 --json 文件保存完整结果。

## 指标含义

- first_payload_ms：HTTP 收到第一个非空字节的耗时，可能只是 FLV/清单头，不等于画面延迟。
- first_frame_ms：从打开流到解出第一帧的耗时，包含网络、格式探测和解码。
- latency-measure 顺序测量不同协议/容器/编码/CDN 候选，limit 控制数量，repeats 控制重复次数；需要跨画质比较时分别传入不同 qn。
- latency-offset 并行解码 FLV 与 HLS，使用共同单调时钟、16×16 画面平均哈希、汉明距离及时间偏移扫描。正的 FLV→HLS 峰值表示 FLV 较早显示相同内容。两个方向均输出曲线；reliable=false（例如静态画面或弱峰）不能据此判断相对延迟。
- latency-anchors 输出媒体时钟与接收时间的推进速率、帧到达间隔，以及 HLS 相邻分片额外发布时间间隔。这些指标用于观察缓冲和抖动，不是绝对直播端到端延迟。
- 分辨率、编码、实际 qn 会影响可比性，应结合输出检查；服务器没有同时提供 FLV/HLS 时无法做双流对比。
- 本地文件被尽快解码，measure-file 的 media_seconds_per_wall_second 大于 1 属于正常情况。

原 Python 版本的历史实测结论另存于 bilibili-live-latency-historical.md，仅作历史参考，不代表当前直播间或当前网络的结果。

## 2026-11-16 fork 延迟改动验证

对照的是本次移植前的原生版本。实验程序为 `tests/latency_benchmark.cpp`，原始结果保存在 `build/latency-validation/`。这轮没有执行真实账号的游戏扫码或登录确认。

| 候选改动 | 测试与结果 | 处理 |
| --- | --- | --- |
| 扫码接口连接预热、复用 | 在同一台机器对 `https://api-sdk.mihoyo.com/` 做无认证 GET，交替顺序比较 12 对请求。移植后实现的中位耗时为新建连接 111.08ms、预热连接 23.15ms；P95 为 224.67ms、25.17ms。所有请求均收到同样的 404 响应，比较的是传输和建连成本。 | 已移植，约减少 87.93ms（79.2%）的请求等待。此结果不能等同于真实扫码接口、最终登录或直播画面的端到端提速。 |
| 横屏/竖屏统一限制到 720p | 4 张游戏截图及 12 个分辨率、二维码尺寸组合，每组重复 7 次。基线识别 112/112，限制后 98/112；4K 横屏和竖屏的 120px 小二维码均由 7/7 降至 0/7。部分大图从约 30～46ms 降至 10～18ms。 | 不采用固定上限，保留当前识别尺寸。 |
| `AV_CODEC_FLAG_LOW_DELAY`、`AV_CODEC_FLAG2_FAST` | 1080p60 H.264（0/2 B 帧）、H.265（2 B 帧）视频，每个变体各 7 次；解出帧数、图像校验值相同，首帧前积压仍为 0/2/2 帧。再按媒体 DTS 节奏喂入有 B 帧的视频，每个变体重复 3 次，首帧耗时差异不足 1ms。 | 未验证到减少缓冲或稳定的耗时收益，不采用新增标志。 |
| 最新帧替换、切片解码、FLV 优先、CDN 选择 | 当前原生实现已有这些机制，节点测速使用 GET 首个有效字节。 | 保留现有实现；HEAD 响应快不能证明直播内容更靠近实时。 |
| 可配置直播缓冲/确认等待 | 这些功能主动增加等待时间。 | 不作为降延迟优化移植。 |

网络移植参考 [iankwan827 的连接复用与预热改动](https://github.com/iankwan827/MHY_Scanner/commit/78b17759ebb38d22a3bba949cd8039aca371c891)，同时遵循其[后续撤回 Passport 长连接尝试](https://github.com/iankwan827/MHY_Scanner/commit/01c801e890ac6275d79e4c7aef22f88ec0a7e846)的兼容性经验，使用当前 Qt 网络层重新实现。缩放和解码候选来自 [zpy2384198360-web 的低延迟改动](https://github.com/zpy2384198360-web/MHY_Scanner/commit/fb77e2c7dadb7de8021f2f1711134d699e7d4890)。

官服监视启动后，在独立网络线程预热 `api-sdk.mihoyo.com`，每 40 秒维护一次，仅该源的请求共享连接。预热最多等待 4 秒，实际扫码请求可以中断尚未结束的预热；识别线程不等待预热完成。每个请求独立设置头部，关闭共享 Cookie 和认证状态的自动复用。Passport、B服以及直播请求仍使用原来的独立传输。线程安排遵循 [Qt 对 QNetworkAccessManager 所属线程的要求](https://doc.qt.io/qt-6/qnetworkaccessmanager.html#details)。

验证包含原有 21 组功能测试、新增 5 组本地 HTTP 测试（连接复用、凭据隔离、其他域名分流、预热阻塞、取消、超时及响应大小），均通过。更新后的程序读取公开直播 10 秒，解码 623 帧、扫描 231 帧、重连 0 次；从直播中途接入到下一个关键帧之前出现了 HEVC 参考帧告警，最终正常解码及停止。

构建后可复现独立阶段的对照，不需要账号：

~~~powershell
$env:PATH = "$PWD/.deps/Qt/bin;$PWD/build/Release;$env:PATH"
$env:QT_PLUGIN_PATH = "$PWD/.deps/Qt/plugins"
$env:QT_QPA_PLATFORM = 'offscreen'
.\build\Release\mhy_latency_bench.exe qr qr-result.json
.\build\Release\mhy_latency_bench.exe network-production network-result.json
.\build\Release\mhy_latency_bench.exe decode decoder-result.json sample.mp4 7
.\build\Release\mhy_latency_bench.exe decode paced-result.json sample.mp4 3 --paced
~~~

`qr` 使用仓库内样例和离线生成二维码，按轮次交换测试顺序。`network-production` 需要联网，启动预热后等待 500ms，再交替调用基线和实际移植后的传输层。`decode` 的变体 0 为当前切片解码，1 增加 LOW_DELAY，2 再增加 FAST；`--paced` 按输入视频的 DTS 喂包，只衡量本地解码阶段，不模拟平台推流/CDN 延迟。网络中位数使用中间两项的均值，P95 使用最近秩法。

