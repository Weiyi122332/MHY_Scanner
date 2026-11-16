#include "QRScanner.h"
#include "Json.hpp"
#include "Network.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QEventLoop>
#include <QTimer>
#include <QThread>
#include <opencv2/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <thread>
extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/adler32.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
Json stats(std::vector<double> samples)
{
    if (samples.empty())
        return nullptr;
    std::sort(samples.begin(), samples.end());
    const auto n = samples.size();
    return { { "n", n },
             { "median_ms", n % 2 ? samples[n / 2] : (samples[n / 2 - 1] + samples[n / 2]) / 2 },
             { "p95_ms", samples[size_t(std::ceil(n * .95)) - 1] } };
}
cv::Size scanSize(cv::Size source, bool capped)
{
    if (capped)
    {
        const bool portrait = source.height > source.width;
        const double factor = std::min(
            { 1., double(portrait ? 720 : 1280) / source.width, double(portrait ? 1280 : 720) / source.height });
        return { std::max(1, int(source.width * factor)), std::max(1, int(source.height * factor)) };
    }
    if (source.width >= source.height && source.height != 480 && source.height != 720)
        return { int(source.width / 1.5), int(source.height / 1.5) };
    return source;
}
cv::Mat scaled(const cv::Mat& source, cv::Size size)
{
    cv::Mat output(size, CV_8UC3);
    auto* scaler = sws_getContext(source.cols, source.rows, AV_PIX_FMT_BGR24, size.width, size.height, AV_PIX_FMT_BGR24,
                                  SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!scaler)
        throw std::runtime_error("scaler");
    const uint8_t* input[] = { source.data };
    int inStride[] = { int(source.step) }, outStride[] = { int(output.step) };
    uint8_t* data[] = { output.data };
    sws_scale(scaler, input, inStride, 0, source.rows, data, outStride);
    sws_freeContext(scaler);
    return output;
}
Json qrBench(int repeats)
{
    QRScanner scanner(QString(BENCH_ROOT) + "/ScanModel");
    Json rows = Json::array();
    auto run = [&](const std::string& name, const cv::Mat& source, const std::string& expected) {
        std::vector<double> times[2];
        int found[2]{};
        for (int r = -1; r < repeats; ++r)
            for (int v0 = 0; v0 < 2; ++v0)
            {
                const int v = (v0 + (r & 1)) % 2;
                const auto start = Clock::now();
                auto image = scaled(source, scanSize(source.size(), v));
                const auto values = scanner.decode(image);
                const auto elapsed = ms(start);
                if (r < 0)
                    continue;
                times[v].push_back(elapsed);
                found[v] += expected.empty() ? !values.empty() :
                                               std::find(values.begin(), values.end(), expected) != values.end();
            }
        rows.push_back({ { "case", name },
                         { "width", source.cols },
                         { "height", source.rows },
                         { "baseline", stats(times[0]) },
                         { "cap720", stats(times[1]) },
                         { "baseline_hits", found[0] },
                         { "cap720_hits", found[1] } });
        std::cerr << "qr " << name << " " << found[0] << "/" << found[1] << "\n";
    };
    for (const auto name :
         { "bh3_qrcode_1080.png", "hk4e_qrcode_1080.png", "hkrpg_qrcode_1080.png", "zzz_qrcode_1440.png" })
    {
        auto frame = readImage(QString(BENCH_ROOT) + "/doc/image/" + name);
        if (frame.empty())
            throw std::runtime_error("missing screenshot");
        run(name, frame, {});
    }
    const std::string payload = "https://example.invalid/?ticket=LATENCY_TEST_ONLY_00000001&biz_key=hk4e_cn";
    for (const auto size : { cv::Size(1920, 1080), cv::Size(3840, 2160), cv::Size(1080, 1920), cv::Size(2160, 3840) })
        for (int edge : { 120, 180, 280 })
        {
            cv::Mat frame(size, CV_8UC3, cv::Scalar(42, 60, 72));
            auto qr = encodeQrImage(payload, edge).convertToFormat(QImage::Format_RGB888);
            cv::Mat q(qr.height(), qr.width(), CV_8UC3, qr.bits(), qr.bytesPerLine());
            q.copyTo(frame(cv::Rect((size.width - edge) / 2, (size.height - edge) / 2, edge, edge)));
            run(std::to_string(size.width) + "x" + std::to_string(size.height) + "_qr" + std::to_string(edge), frame,
                payload);
        }
    return { { "type", "qr_resize" }, { "repeats", repeats }, { "cases", rows } };
}
Json request(QNetworkAccessManager& manager, const QUrl& url)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, "MHY_Scanner/2.0");
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    const auto start = Clock::now();
    auto* reply = manager.get(req);
    double connected = -1, first = -1;
    QObject::connect(reply, &QNetworkReply::encrypted, &loop, [&] { connected = ms(start); });
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        if (first < 0)
            first = ms(start);
        reply->readAll();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, reply, &QNetworkReply::abort);
    timer.start(6000);
    if (!reply->isFinished())
        loop.exec();
    Json row = { { "total_ms", ms(start) },
                 { "tls_ms", connected },
                 { "first_byte_ms", first },
                 { "status", reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() },
                 { "error", reply->errorString().toStdString() },
                 { "http2", reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool() } };
    delete reply;
    return row;
}
Json networkBench(int repeats)
{
    // Unauthenticated GET to the host root only; no QR tickets or account requests.
    QUrl url("https://api-sdk.mihoyo.com/");
    QNetworkAccessManager reused;
    auto warmup = request(reused, url);
    Json rows = Json::array();
    std::vector<double> cold, warm;
    for (int i = 0; i < repeats; ++i)
    {
        for (int v0 = 0; v0 < 2; ++v0)
        {
            const int v = (v0 + i) % 2;
            Json row;
            if (v)
                row = request(reused, url);
            else
            {
                QNetworkAccessManager fresh;
                row = request(fresh, url);
            }
            row["variant"] = v ? "reused" : "fresh";
            row["round"] = i;
            if (row["status"].get<int>() != 0)
                (v ? warm : cold).push_back(row["total_ms"].get<double>());
            rows.push_back(row);
            QThread::msleep(150);
        }
        std::cerr << "network " << i + 1 << "/" << repeats << "\n";
    }
    return { { "type", "unauthenticated_host_root_get" },
             { "warmup", warmup },
             { "fresh", stats(cold) },
             { "reused", stats(warm) },
             { "samples", rows } };
}
Json productionNetworkBench(int repeats)
{
    const std::string origin = "https://api-sdk.mihoyo.com/";
    const auto created = Clock::now();
    auto warm = prewarmedHttp(defaultHttp(), origin);
    const double construction = ms(created);
    QThread::msleep(500);
    Json rows = Json::array();
    std::vector<double> times[2];
    for (int i = 0; i < repeats; ++i)
        for (int v0 = 0; v0 < 2; ++v0)
        {
            const int v = (v0 + i) % 2;
            HttpRequest req{ "GET", origin };
            req.timeoutMs = 6000;
            const auto start = Clock::now();
            const auto response = (v ? *warm : defaultHttp()).send(req);
            const double elapsed = ms(start);
            if (response.status)
                times[v].push_back(elapsed);
            rows.push_back({ { "variant", v ? "prewarmed" : "fresh" },
                             { "round", i },
                             { "total_ms", elapsed },
                             { "status", response.status },
                             { "error", response.error } });
            QThread::msleep(150);
        }
    return { { "type", "production_transport_host_root_get" },
             { "construction_ms", construction },
             { "fresh", stats(times[0]) },
             { "prewarmed", stats(times[1]) },
             { "samples", rows } };
}
Json decodeOnce(const std::string& path, int variant, bool paced)
{
    AVFormatContext* format = nullptr;
    if (avformat_open_input(&format, path.c_str(), nullptr, nullptr) < 0)
        throw std::runtime_error("open input");
    std::unique_ptr<AVFormatContext, void (*)(AVFormatContext*)> fmt(format, [](auto* p) { avformat_close_input(&p); });
    if (avformat_find_stream_info(format, nullptr) < 0)
        throw std::runtime_error("stream info");
    const AVCodec* decoder = nullptr;
    const int index = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (index < 0)
        throw std::runtime_error("video missing");
    auto* cc = avcodec_alloc_context3(decoder);
    std::unique_ptr<AVCodecContext, void (*)(AVCodecContext*)> codec(cc, [](auto* p) { avcodec_free_context(&p); });
    avcodec_parameters_to_context(cc, format->streams[index]->codecpar);
    cc->thread_count = 2;
    cc->thread_type = FF_THREAD_SLICE;
    if (variant >= 1)
        cc->flags |= AV_CODEC_FLAG_LOW_DELAY;
    if (variant >= 2)
        cc->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(cc, decoder, nullptr) < 0)
        throw std::runtime_error("codec open");
    std::unique_ptr<AVFrame, void (*)(AVFrame*)> frame(av_frame_alloc(), [](auto* p) { av_frame_free(&p); });
    std::unique_ptr<AVPacket, void (*)(AVPacket*)> pkt(av_packet_alloc(), [](auto* p) { av_packet_free(&p); });
    const double unit = av_q2d(format->streams[index]->time_base);
    double firstDts = 0, latency = -1, codecMs = 0;
    int packets = 0, count = 0, lead = 0, errors = 0;
    uint32_t checksum = 1;
    std::vector<double> ages;
    auto start = Clock::now();
    auto receive = [&] {
        while (true)
        {
            auto t = Clock::now();
            int code = avcodec_receive_frame(cc, frame.get());
            codecMs += ms(t);
            if (code < 0)
            {
                if (code != AVERROR(EAGAIN) && code != AVERROR_EOF)
                    ++errors;
                break;
            }
            if (count++ == 0)
            {
                latency = ms(start);
                lead = packets - count;
            }
            if (paced && frame->best_effort_timestamp != AV_NOPTS_VALUE)
                ages.push_back(ms(start) - (frame->best_effort_timestamp * unit - firstDts) * 1000);
            std::vector<uint8_t> pixels(
                av_image_get_buffer_size(AVPixelFormat(frame->format), frame->width, frame->height, 1));
            av_image_copy_to_buffer(pixels.data(), int(pixels.size()), frame->data, frame->linesize,
                                    AVPixelFormat(frame->format), frame->width, frame->height, 1);
            checksum = av_adler32_update(checksum, pixels.data(), unsigned(pixels.size()));
            av_frame_unref(frame.get());
        }
    };
    while (av_read_frame(format, pkt.get()) >= 0)
    {
        if (pkt->stream_index == index)
        {
            if (packets++ == 0)
            {
                firstDts = pkt->dts * unit;
                start = Clock::now();
            }
            if (paced && pkt->dts != AV_NOPTS_VALUE)
                std::this_thread::sleep_until(
                    start + std::chrono::microseconds((long long)((pkt->dts * unit - firstDts) * 1000000)));
            auto t = Clock::now();
            int code = avcodec_send_packet(cc, pkt.get());
            codecMs += ms(t);
            if (code < 0)
                ++errors;
            receive();
        }
        av_packet_unref(pkt.get());
    }
    avcodec_send_packet(cc, nullptr);
    receive();
    return { { "variant", variant },
             { "frames", count },
             { "packets", packets },
             { "errors", errors },
             { "decode_ms", codecMs },
             { "first_frame_ms", latency },
             { "first_frame_packet_backlog", lead },
             { "frame_age", stats(ages) },
             { "checksum", checksum },
             { "codec", decoder->name } };
}
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    av_log_set_level(AV_LOG_ERROR);
    const auto args = app.arguments();
    try
    {
        if (args.size() < 3)
            throw std::runtime_error("usage: mhy_latency_bench qr|network|decode output.json [video] [repeats]");
        const auto mode = args[1];
        Json result;
        if (mode == "qr")
            result = qrBench(7);
        else if (mode == "network")
            result = networkBench(12);
        else if (mode == "network-production")
            result = productionNetworkBench(12);
        else if (mode == "decode")
        {
            if (args.size() < 4)
                throw std::runtime_error("missing video");
            Json rows = Json::array();
            const int repeats = args.size() >= 5 ? args[4].toInt() : 5;
            for (int i = 0; i < repeats; ++i)
                for (int v = 0; v < 3; ++v)
                {
                    auto row = decodeOnce(args[3].toStdString(), (v + i) % 3, args.contains("--paced"));
                    row["round"] = i;
                    rows.push_back(row);
                    std::cerr << "decode " << i << " " << v << "\n";
                }
            result = { { "type", "decoder_flags" },
                       { "file", args[3].toStdString() },
                       { "paced", args.contains("--paced") },
                       { "samples", rows } };
        }
        else
            throw std::runtime_error("unknown mode");
        QFile file(args[2]);
        if (!file.open(QIODevice::WriteOnly))
            throw std::runtime_error("output");
        file.write(QByteArray::fromStdString(result.dump(2)));
        std::cout << result.dump(2) << std::endl;
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
