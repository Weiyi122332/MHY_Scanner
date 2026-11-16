#include "LiveDiagnostics.h"
#include <QDateTime>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>
#include <memory>
#include <set>
#include <thread>
#include <opencv2/imgproc.hpp>
extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}
namespace
{
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point origin)
{
    return std::chrono::duration<double>(Clock::now() - origin).count();
}
double median(std::vector<double> values)
{
    if (values.empty())
        return 0;
    std::sort(values.begin(), values.end());
    const auto n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2;
}
const std::string userAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/126.0.0.0 Safari/537.36";
Headers headers()
{
    return { { "User-Agent", userAgent }, { "Referer", "https://live.bilibili.com/" }, { "Accept", "*/*" } };
}
Json candidateJson(const BiliCandidate& c, bool url = false)
{
    Json value = {
        { "protocol", c.protocol }, { "format", c.format },     { "codec", c.codec }, { "qn", c.qn },
        { "host", cdnHost(c.url) }, { "p2p", isP2pCdn(c.url) }, { "width", c.width }, { "height", c.height }
    };
    if (url)
        value["url"] = c.url;
    return value;
}
int bitDistance(const FrameHash& a, const FrameHash& b)
{
    int n = 0;
    for (int i = 0; i < 4; ++i)
        n += std::popcount(a[i] ^ b[i]);
    return n;
}
struct Timeline
{
    std::vector<TimedFrame> frames;
    double firstFrameMs = -1;
    int width = 0, height = 0;
    std::string codec, error;
    Json summary() const
    {
        Json value = { { "ok", !frames.empty() }, { "frames", frames.size() }, { "first_frame_ms", firstFrameMs },
                       { "width", width },        { "height", height },        { "codec", codec },
                       { "error", error } };
        if (frames.size() < 2)
            return value;
        auto start = std::find_if(frames.begin(), frames.end(),
                                  [&](const auto& f) { return f.wall >= frames.front().wall + 2; });
        if (std::distance(start, frames.end()) < 20)
            start = frames.begin();
        const auto wall = frames.back().wall - start->wall, media = frames.back().media - start->media;
        value["wall_span_seconds"] = wall;
        value["media_span_seconds"] = media;
        value["media_seconds_per_wall_second"] = wall > 0 ? Json(media / wall) : Json();
        std::vector<double> gaps;
        for (auto i = start + 1; i != frames.end(); ++i)
            gaps.push_back(i->wall - (i - 1)->wall);
        value["median_frame_arrival_gap_ms"] = median(gaps) * 1000;
        return value;
    }
};
struct Deadline
{
    Clock::time_point end, io;
};
int interrupt(void* context)
{
    const auto& d = *static_cast<Deadline*>(context);
    return Clock::now() >= d.end || Clock::now() >= d.io;
}
Timeline
decode(const std::string& url, int seconds, Clock::time_point origin, bool hashes = true, bool firstOnly = false)
{
    Timeline result;
    const auto started = Clock::now();
    Deadline deadline{ started + std::chrono::seconds(seconds), started + std::chrono::seconds(8) };
    AVFormatContext* raw = avformat_alloc_context();
    if (!raw)
    {
        result.error = "allocation failed";
        return result;
    }
    raw->interrupt_callback = { interrupt, &deadline };
    AVDictionary* settings = nullptr;
    for (const auto& [k, v] : Headers{ { "user_agent", userAgent },
                                       { "headers", "Referer: https://live.bilibili.com/\r\n" },
                                       { "rw_timeout", "5000000" },
                                       { "probesize", "32768" },
                                       { "analyzeduration", "1000000" },
                                       { "fflags", "nobuffer" } })
        av_dict_set(&settings, k.c_str(), v.c_str(), 0);
    const int opened = avformat_open_input(&raw, url.c_str(), nullptr, &settings);
    av_dict_free(&settings);
    if (opened < 0)
    {
        if (raw)
            avformat_close_input(&raw);
        result.error = "open failed or timed out";
        return result;
    }
    std::unique_ptr<AVFormatContext, void (*)(AVFormatContext*)> format(raw, [](auto* p) { avformat_close_input(&p); });
    deadline.io = Clock::now() + std::chrono::seconds(8);
    if (avformat_find_stream_info(raw, nullptr) < 0)
    {
        result.error = "stream info unavailable";
        return result;
    }
    const AVCodec* decoder = nullptr;
    const auto index = av_find_best_stream(raw, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (index < 0 || !decoder)
    {
        result.error = "no video";
        return result;
    }
    auto* cc = avcodec_alloc_context3(decoder);
    if (!cc)
    {
        result.error = "allocation failed";
        return result;
    }
    std::unique_ptr<AVCodecContext, void (*)(AVCodecContext*)> codec(cc, [](auto* p) { avcodec_free_context(&p); });
    avcodec_parameters_to_context(cc, raw->streams[index]->codecpar);
    cc->thread_count = 2;
    cc->thread_type = FF_THREAD_SLICE;
    if (avcodec_open2(cc, decoder, nullptr) < 0)
    {
        result.error = "decoder initialization failed";
        return result;
    }
    result.codec = decoder->name;
    result.width = cc->width;
    result.height = cc->height;
    std::unique_ptr<AVFrame, void (*)(AVFrame*)> frame(av_frame_alloc(), [](auto* p) { av_frame_free(&p); });
    std::unique_ptr<AVPacket, void (*)(AVPacket*)> packet(av_packet_alloc(), [](auto* p) { av_packet_free(&p); });
    if (!frame || !packet)
    {
        result.error = "allocation failed";
        return result;
    }
    SwsContext* scaler = nullptr;
    while (Clock::now() < deadline.end && result.frames.size() < 120000)
    {
        deadline.io = Clock::now() + std::chrono::seconds(8);
        const auto read = av_read_frame(raw, packet.get());
        if (read == AVERROR(EAGAIN))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (read < 0)
            break;
        if (packet->stream_index == index && avcodec_send_packet(cc, packet.get()) >= 0)
        {
            while (avcodec_receive_frame(cc, frame.get()) >= 0)
            {
                TimedFrame record;
                record.wall = elapsed(origin);
                record.media = frame->best_effort_timestamp == AV_NOPTS_VALUE ?
                                   0 :
                                   frame->best_effort_timestamp * av_q2d(raw->streams[index]->time_base);
                if (result.frames.empty())
                    result.firstFrameMs = elapsed(started) * 1000;
                if (hashes)
                {
                    scaler = sws_getCachedContext(scaler, frame->width, frame->height, AVPixelFormat(frame->format), 64,
                                                  64, AV_PIX_FMT_GRAY8, SWS_AREA, nullptr, nullptr, nullptr);
                    if (!scaler)
                    {
                        result.error = "pixel conversion failed";
                        break;
                    }
                    cv::Mat gray(64, 64, CV_8UC1);
                    uint8_t* data[] = { gray.data };
                    int stride[] = { int(gray.step) };
                    sws_scale(scaler, frame->data, frame->linesize, 0, frame->height, data, stride);
                    record.hash = frameHash(gray);
                }
                result.frames.push_back(record);
                av_frame_unref(frame.get());
                if (firstOnly)
                    break;
            }
        }
        av_packet_unref(packet.get());
        if ((firstOnly && !result.frames.empty()) || !result.error.empty())
            break;
    }
    if (scaler)
        sws_freeContext(scaler);
    if (result.frames.empty() && result.error.empty())
        result.error = "no decoded frames before deadline";
    return result;
}
Json publication(const std::string& initial, int seconds)
{
    const auto started = Clock::now();
    std::string url = initial;
    std::map<long long, double> seen, durations;
    int polls = 0;
    while (elapsed(started) < seconds)
    {
        HttpRequest request{ "GET", url, {}, headers() };
        request.timeoutMs = std::min(6000, std::max(1, int((seconds - elapsed(started)) * 1000)));
        const auto response = defaultHttp().send(request);
        if (response.ok())
        {
            ++polls;
            long long sequence = -1;
            double duration = 1;
            bool child = false;
            for (auto line : QString::fromStdString(response.body).split('\n'))
            {
                line = line.trimmed();
                if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:"))
                    sequence = line.mid(22).toLongLong();
                else if (line.startsWith("#EXT-X-STREAM-INF:"))
                    child = true;
                else if (line.startsWith("#EXTINF:"))
                    duration = line.mid(8).section(',', 0, 0).toDouble();
                else if (!line.isEmpty() && !line.startsWith('#'))
                {
                    if (child)
                    {
                        url = QUrl(QString::fromStdString(url)).resolved(QUrl(line)).toString().toStdString();
                        break;
                    }
                    if (sequence >= 0)
                    {
                        seen.try_emplace(sequence, elapsed(started));
                        durations[sequence] = duration;
                        ++sequence;
                    }
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    std::vector<double> lag;
    for (auto i = seen.begin(); i != seen.end(); ++i)
    {
        const auto next = std::next(i);
        if (next == seen.end())
            break;
        if (i->second > 0.5 && next->first == i->first + 1)
            lag.push_back(next->second - i->second - durations[i->first]);
    }
    return { { "ok", lag.size() >= 2 },
             { "polls", polls },
             { "segments", seen.size() },
             { "median_extra_publication_interval_seconds", lag.empty() ? Json() : Json(median(lag)) } };
}
std::optional<BiliCandidate> choose(const std::vector<BiliCandidate>& all, const std::string& protocol)
{
    std::vector<BiliCandidate> items;
    for (const auto& c : all)
        if (c.protocol == protocol)
            items.push_back(c);
    return selectCandidate(items);
}
}
FrameHash frameHash(const cv::Mat& image)
{
    FrameHash hash{};
    if (image.empty())
        return hash;
    cv::Mat gray, small;
    if (image.channels() == 1)
        gray = image;
    else
        cv::cvtColor(image, gray, cv::COLOR_BGR2GRAY);
    cv::resize(gray, small, { 16, 16 }, 0, 0, cv::INTER_AREA);
    const auto mean = cv::mean(small)[0];
    for (int i = 0; i < 256; ++i)
        if (small.at<uint8_t>(i / 16, i % 16) > mean)
            hash[i / 64] |= uint64_t(1) << (i % 64);
    return hash;
}
Json alignmentCurve(const std::vector<TimedFrame>& a, const std::vector<TimedFrame>& b)
{
    if (a.size() < 10 || b.size() < 10)
        return { { "ok", false }, { "reason", "too few frames" } };
    Json shifts = Json::array(), counts = Json::array(), rates = Json::array();
    std::vector<double> rateValues;
    int bestCount = -1;
    double bestError = 1e100, peak = 0, peakRate = 0;
    for (int step = -40; step <= 40; ++step)
    {
        const double shift = step / 10.0;
        int count = 0, considered = 0;
        double error = 0;
        for (size_t i = 0; i < a.size(); i += 3)
        {
            const auto target = a[i].wall + shift;
            auto near = std::lower_bound(b.begin(), b.end(), target - 0.35,
                                         [](const TimedFrame& f, double t) { return f.wall < t; });
            bool any = false;
            double best = 1e100;
            for (; near != b.end() && near->wall <= target + 0.35; ++near)
            {
                any = true;
                if (bitDistance(a[i].hash, near->hash) <= 22)
                    best = std::min(best, std::abs(near->wall - target));
            }
            if (any)
                ++considered;
            if (best < 1e99)
            {
                ++count;
                error += best;
            }
        }
        const double rate = considered ? double(count) / considered : 0;
        shifts.push_back(shift);
        counts.push_back(count);
        rates.push_back(rate);
        rateValues.push_back(rate);
        if (count > bestCount || (count == bestCount && error < bestError))
        {
            bestCount = count;
            bestError = error;
            peak = shift;
            peakRate = rate;
        }
    }
    const double baseline = median(rateValues);
    return { { "ok", true },
             { "peak_shift_seconds", peak },
             { "peak_count", bestCount },
             { "peak_rate", peakRate },
             { "baseline_rate", baseline },
             { "reliable", peakRate - baseline >= 0.10 && bestCount >= 10 },
             { "shifts", shifts },
             { "counts", counts },
             { "rates", rates } };
}
Json inspectLive(const std::string& room, int quality, bool includeUrls)
{
    const auto info = LiveResolver().inspectBili(room, quality);
    Json candidates = Json::array();
    for (const auto& c : info.candidates)
        candidates.push_back(candidateJson(c, includeUrls));
    return { { "status", int(info.status) },
             { "room", info.room },
             { "qualities", info.qualities },
             { "candidates", candidates } };
}
Json measureLive(const std::string& room, int quality, int seconds, int repeats, int limit)
{
    const auto info = LiveResolver().inspectBili(room, quality);
    if (info.status != LiveStreamStatus::Normal)
        return { { "status", int(info.status) } };
    auto candidates = info.candidates;
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const auto& a, const auto& b) { return candidateRank(a) > candidateRank(b); });
    Json measurements = Json::array();
    std::set<std::string> seen;
    int total = 0;
    for (const auto& c : candidates)
    {
        const auto key = c.protocol + "/" + c.format + "/" + c.codec + "/" + cdnHost(c.url);
        if (!seen.insert(key).second)
            continue;
        if (total++ >= limit)
            break;
        Json item = candidateJson(c), runs = Json::array();
        std::vector<double> firstByte, firstFrame;
        for (int n = 0; n < repeats; ++n)
        {
            HttpRequest req{ "GET", c.url, {}, headers() };
            req.firstPayloadOnly = true;
            req.timeoutMs = 5000;
            auto start = Clock::now();
            const auto response = defaultHttp().send(req);
            const double byteMs = elapsed(start) * 1000;
            auto decoded = decode(c.url, seconds, Clock::now(), false);
            auto data = decoded.summary();
            data["first_payload_ms"] = response.ok() && !response.body.empty() ? Json(byteMs) : Json();
            if (response.ok() && !response.body.empty())
                firstByte.push_back(byteMs);
            if (decoded.firstFrameMs >= 0)
                firstFrame.push_back(decoded.firstFrameMs);
            runs.push_back(data);
        }
        item["median_first_payload_ms"] = firstByte.empty() ? Json() : Json(median(firstByte));
        item["median_first_frame_ms"] = firstFrame.empty() ? Json() : Json(median(firstFrame));
        item["runs"] = runs;
        measurements.push_back(item);
    }
    return {
        { "status", 0 }, { "room", info.room }, { "qualities", info.qualities }, { "measurements", measurements }
    };
}
Json compareLive(const std::string& room, int quality, int seconds, bool anchors)
{
    const auto info = LiveResolver().inspectBili(room, quality);
    if (info.status != LiveStreamStatus::Normal)
        return { { "status", int(info.status) } };
    const auto flv = choose(info.candidates, "http_stream"), hls = choose(info.candidates, "http_hls");
    if (!flv || !hls)
        return { { "status", 3 }, { "reason", "FLV and HLS candidates are both required" } };
    const auto origin = Clock::now();
    auto a = std::async(std::launch::async, [&] { return decode(flv->url, seconds, origin, !anchors); });
    auto b = std::async(std::launch::async, [&] { return decode(hls->url, seconds, origin, !anchors); });
    std::future<Json> poll;
    if (anchors)
        poll = std::async(std::launch::async, [&] { return publication(hls->url, seconds); });
    const auto first = a.get(), second = b.get();
    Json result = { { "status", first.frames.empty() || second.frames.empty() ? 3 : 0 },
                    { "flv", candidateJson(*flv) },
                    { "hls", candidateJson(*hls) },
                    { "flv_decode", first.summary() },
                    { "hls_decode", second.summary() } };
    if (anchors)
        result["hls_publication"] = poll.get();
    else
    {
        result["flv_to_hls"] = alignmentCurve(first.frames, second.frames);
        result["hls_to_flv"] = alignmentCurve(second.frames, first.frames);
        result["interpretation"] = "A positive FLV-to-HLS shift means FLV showed matching content earlier; unreliable "
                                   "curves do not establish a latency difference.";
    }
    return result;
}
Json measureFile(const std::string& path, int seconds)
{
    return decode(path, seconds, Clock::now()).summary();
}
