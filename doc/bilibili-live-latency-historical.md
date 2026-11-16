> 历史记录：以下数据来自迁移前的 Python 版本。现有工具已合并到原生 CLI，使用方法见 [live-diagnostics.md](live-diagnostics.md)。文中的旧命令仅用于说明原测量过程。

# B 站直播拉流方式对比报告

## 结论

**采用「延迟优先」策略**：先按传输方式排序（协议 → 容器 → CDN 类型），再实测候选 CDN 节点的
首字节耗时并选择最快的那个，画质只在同一延迟等级内作为排序依据。

在 4 个画质档位、多个直播间上的实测结果：

| 画质 (qn) | 分辨率 | FLV 领先 HLS/fMP4 | 镜像自检 |
| --- | --- | --- | --- |
| 原画 10000 | 1920×1080 | **+1.10 s ~ +1.90 s** | 一致 |
| 蓝光 400 | 1920×1080 | **+1.90 s** | 一致 |
| 超清 250 | 1280×720 | **+1.40 s** | 一致 |
| 高清 150 | 854×480 | **+1.30 s** | 一致 |

再测一次最高与中间档位复核：qn=10000 **+1.60 s**、qn=250 **+0.90 s**，结论稳定。

原始数据中峰值匹配率 42.5%–81.0%、非峰值匹配率 0.0%–15.7%，且峰值位置精确镜像
（FLV→HLS 得到 `+s`，HLS→FLV 得到 `-s`），说明结果不是匹配算法的偏向造成的。

---

## 1. 对比对象

Bilibili 的 `getRoomPlayInfo` 对同一个直播间会同时返回多种传输方式，二者行为完全不同：

| 传输方式 | 选流规则 |
| --- | --- |
| **渐进式** | `http_stream` / `flv` / `avc` — 编码器边写边推，解码器拿到第一块就能出画 |
| **分片式** | `http_hls` / `fmp4`（回退 `ts`）— 每片 1 秒，必须等整片写完才能解码 |

业界常见经验认为"低延迟 HLS/fMP4"更快。实测表明这个前提在当前 CDN 行为下**不成立**。

## 2. 分片式 HLS 的请求参数

```
qn=30000&codec=0,1,2&format=0,1,2&mask=0&no_playurl=0
&platform=web&protocol=0,1&eotf=0,1,2
```

其中 `mask` / `eotf` / 完整的 `codec=0,1,2` 是必须的：不加这些字段，接口不会返回
AV1 与 HDR/fMP4 变体，`accept_qn` 也可能被截断。

画质协商（本项目已采纳）：

1. 先请求一次，从**所有** `codec.accept_qn` 里收集账号可用的 qn 列表；
2. 取最大值作为目标 qn；
3. 再用该 qn 请求一次，按 `current_qn == 目标 qn` 挑流。

P2P 边缘节点（302ppio / 302kodo / `.mcdn.bilivideo` / szbdyd.com 等）会引入中继延迟，
本项目已过滤（`is_p2p_cdn`）。

## 3. 为什么 FLV 更快

从 m3u8 播放列表可以直接看出原因：

```
#EXT-X-TARGETDURATION:1
#EXT-X-MEDIA-SEQUENCE:1789546076
#EXTINF:1.00,4be01|87aceb12
1789546076.m4s
#EXTINF:1.00,2c8aa|1e576e24
1789546077.m4s
...
```

HLS 每片 **1 秒**，且播放器**必须等一个分片写完**才能请求和解码它。也就是说，任何时刻
最新的可播放内容天然落后 0–1 秒（平均约 0.5 秒），再叠加播放器在直播边缘的缓冲策略，
最终稳定在 1.1–1.9 秒。

FLV 是分块传输的连续流，编码器写出多少就能解码多少，没有"等一个完整分片"的强制延迟。
两者媒体时钟推进速率都接近实时（约 1.000），差别只在**起始偏移**，这正是相关对齐测量到的量。

## 4. 测量方法

工具在 `python/tools/` 下，可复现：

```powershell
# 单次对齐扫描（主测量）
python tools\latency_offset.py --room 6 --qn 10000 --seconds 20 --cookie-file ck.txt

# 全画质档位对比
foreach ($qn in 10000,400,250,150) {
  python tools\latency_offset.py --room 6 --qn $qn --seconds 20 --cookie-file ck.txt
}

# 各因素（协议 / 画质 / CDN 节点）对首字节耗时的影响
python tools\latency_factors.py --room 6 --cookie-file ck.txt --repeats 3
```

`latency_offset.py` 的做法：

1. 两条流**同时**解码，每帧算一个 1216 位平均哈希（38×32，对编码/分辨率差异鲁棒），
   同时记录该帧到达的墙钟时刻；
2. 把 A 的时间轴平移 `s`，统计 A 的帧有多少能在 B 中找到哈希距离 ≤ 22 且时间差 ≤ 0.35 s 的对应帧；
3. `s` 从 −4 s 扫到 +4 s，曲线峰值位置就是真实偏移：
   * 峰值在 `s > 0` → A 更"新"
   * 峰值在 `s < 0` → B 更"新"
4. 交换 A/B 再扫一遍，真实偏移必然给出镜像峰值。

判据：峰值匹配率必须比非峰值高 ≥ 10 个百分点，否则判定为不可信。实测中所有运行都远超该阈值
（非峰值 0.0%–15.7%）。

### 为什么不用 PTS 直接比较

两条流的 PTS 使用了**互不相干的纪元**：FLV 的媒体时间从约 1.06e6 秒起算，HLS 的从
Unix 时间戳（约 1.79e9）起算。直接相减得到的数字没有意义（早期版本的工具正是因此给出了
"13.7 秒"这类错误结果）。因此改用基于**画面内容**的互相关，它不依赖任何时间基。

## 5. 其他测量

`tools/latency_anchors.py` 提供两个独立于画面匹配的检查：

* **媒体时钟速率**：解码 N 秒，比较媒体 PTS 跨度与墙钟跨度。接近 1.000 表示实时投递。
* **HLS 分片发布延迟**：轮询 m3u8，记录每个分片号首次出现的时刻，用相邻分片的"实际间隔 −
  名义间隔"衡量发布抖动（该做法可抵消 CDN 与本地时钟的偏差）。

## 6. 本项目最终采用的策略（延迟优先）

`mhy_scanner/core/live_stream.py` 的选择顺序，**从上到下依次决定**：

1. **协议**：`http_stream` > `http_hls` > `http_dash`（DASH 需要分别取视频和音频再复用，起播最慢）。
2. **容器**：FLV；HLS 内部 `fmp4` > `ts`（同样码率下 fMP4 分片更小，到得更早）。
3. **CDN 类型**：跳过 P2P / 边缘节点（`isP2PCDN`），它们会引入中继延迟。
4. **实测节点延迟**：对可能胜出的同类候选，**实测首字节耗时**并选最快的（见下）。
5. **画质 `qn`**：只在同一延迟等级内排序。
6. **编码**：`avc` > `hevc` > `av1`，仅用于最后打平。

### 为什么画质排在编码之前

实测发现**编码对延迟没有可测影响**，但它决定画面：真实直播间里最高档位有时只提供 HEVC
（例如房间 6：`qn=10000` 只有 hevc，avc 最高只到 `qn=250`）。如果按"编码优先"排序，会为了
一个与延迟无关的偏好白白丢掉最高画质。因此 `qn` 排在 `codec` 之前。

### 为什么画质排在传输方式之后

传输方式带来 1.1–1.9 秒的差异，而画质档位之间**没有可复现的延迟差异**
（`tools/latency_factors.py` 实测各档位首字节 94–361 ms，顺序不单调，属于噪声）。
所以在延迟优先的前提下，传输方式的权重远高于画质。

### CDN 节点实测

`tools/latency_factors.py` 测得的**节点间**差异是真实且可复现的（同一时间窗内）：

```
d1--cn-gotcha07.bilivideo.com    164 / 195 / 154 / 125 / 148 / 135 / 126 / 179 / 125 ms
d1--cn-gotcha04.bilivideo.com    358 / 373 / 379 ms
```

节点间差距可达 **200 ms 以上**，而且"第一次请求偏慢"并不是稳定现象（首样本中位数
164 ms vs 后续样本 179 ms），所以直接实测比固定偏好某个节点前缀更可靠。

实现要点（`probe_candidate_latency`）：

* 只探测**可能胜出的那一类**候选（协议/容器/CDN 类型相同），一旦出现更差类别就停止；
* **每个 CDN 主机只测一个 URL**，避免同一节点重复请求；
* 每个候选取 **2 次采样的中位数**，一次慢的回程不会误杀一个好节点；
* 并行探测，总预算 6 秒；来不及测的候选**不记为最差**（视为"未知"，交回排序决定）；
* 全部失败时自动退回纯排序结果，不会因为探测失败而选不出流。

实测总解析耗时 0.4–1.5 秒（含探测），换来的是避开慢节点。

### 可关闭

配置文件 `Config/userinfo.json`：

```json
"live_cdn_probe": true
```

环境变量覆盖：`MHY_SCANNER_CDN_PROBE=0` 关闭探测（直接按排序选第一个候选，启动更快）。

### 日志

```
bili cdn probe: d1--cn-gotcha09b.bilivideo.com=185ms, d1--cn-gotcha09.bilivideo.com=191ms (best 185ms)
bili play_info: ladder=[150, 250, 400, 10000] -> http_stream/flv/hevc qn=10000(原画) 1920x1080
                host=d1--cn-gotcha09b.bilivideo.com first_payload=185.3ms p2p=False
```

## 7. 复现结果（原画 qn=10000）

```
===== alignment sweep =====
  FLV -> HLS: peak at shift +1.9s (match 76.0% vs 0.0% off-peak, sharpness +76.0pp)
  HLS -> FLV: peak at shift -1.9s (match 67.3% vs 0.0% off-peak, sharpness +67.3pp)

===== verdict =====
  FLV ahead by +1.90s ; HLS ahead by -1.90s
  mirror check: consistent
  => FLV (http_stream) is 1.90s fresher at qn=10000 (原画)
```

## 8. 环境注意事项：FFmpeg 的 TLS

本次测量中发现一个与延迟无关但会影响使用的问题：本机 `av`（PyAV 18.1.0，
libavformat 62.12.102）**无法打开任何 HTTPS URL**，全部在 30–50 ms 内以
`AVERROR_UNKNOWN (1313558101)` 失败；而 Python 自带的 TLS 访问同一主机只需约 200 ms。

原因：`av` 的 wheel 不附带任何 TLS 库（`av.libs` 里没有 OpenSSL/GnuTLS），
`avformat` 只导入 `secur32`/`crypt32`，即依赖 Windows Schannel，而本机 Schannel 不可用。

为此 `tools/http_bridge.py` 提供了一个本地纯 HTTP 中继：由 Python（urllib + certifi）负责
TLS，FFmpeg 只看到 `http://127.0.0.1:<port>/...`。它会重写 m3u8 里的分片地址、转发 Range
请求、注入 Referer/Cookie。测量工具在检测到直连失败时自动启用它，因此**两条流走的是完全相同的
传输路径**，对比仍然公平。

> 这是测量工具层面的兜底，尚未接入 `mhy_scanner` 运行时。若你的环境里 PyAV 也开不了 HTTPS，
> 直播监视会报"直播流初始化失败"；此时可以安装自带 OpenSSL 的 FFmpeg 构建，或把该中继接进
> `StreamMonitor`。
