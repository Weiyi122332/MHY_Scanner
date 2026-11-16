#include "Monitor.h"
#include "MhyApi.hpp"
#include "Paths.h"
#include "ScannerBase.hpp"
#include <QDateTime>
#include <opencv2/imgproc.hpp>
#include <chrono>
#include <memory>
#include <thread>
extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/time.h>
#include <libswscale/swscale.h>
}
namespace
{
long long ticks()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
using Frame = std::shared_ptr<AVFrame>;
Frame ownFrame(AVFrame* frame)
{
    return { frame, [](AVFrame* p) { av_frame_free(&p); } };
}
}
Monitor::Monitor(MonitorOptions options, QObject* parent) : QThread(parent), options_(std::move(options)) {}
Monitor::~Monitor()
{
    stop();
    wait();
}
void Monitor::stop()
{
    stop_ = true;
    wake_.notify_all();
}
void Monitor::approve(bool yes)
{
    decision_ = yes ? 1 : -1;
    wake_.notify_all();
}
bool Monitor::pause(int ms)
{
    std::unique_lock lock(wakeMutex_);
    return !wake_.wait_for(lock, std::chrono::milliseconds(ms), [&] { return stopped(); });
}
long long Monitor::urlExpiry(const std::string& url)
{
    const auto value = urlParam(url, "expires");
    if (!validUid(value))
        return 0;
    try
    {
        return std::stoll(value);
    }
    catch (...)
    {
        return 0;
    }
}
int Monitor::interrupt(void* opaque)
{
    auto& self = *static_cast<Monitor*>(opaque);
    const auto now = ticks();
    return self.stopped() || (self.ioDeadline_ > 0 && now > self.ioDeadline_) ||
           (self.frameDeadline_ > 0 && now > self.frameDeadline_);
}
void Monitor::handleQr(const std::string& text)
{
    if (stopped())
        return;
    const auto parsed = parseGameQr(text);
    if (!parsed)
        return;
    const auto accountType = stringField(options_.account, "type");
    if (accountType != "官服" && accountType != "崩坏3B服")
        return;
    const bool bili = accountType == "崩坏3B服";
    if (bili && parsed->game != GameType::Honkai3)
        return;
    halt_ = true; // Stop capture/decode immediately; only this scan worker handles login.
    MhyApi api(scanHttp_ ? *scanHttp_ : defaultHttp(), &stop_);
    std::string passport;
    const bool first = bili ? api.scanCheck(parsed->ticket) == ScanRet::SUCCESS :
                              !(passport = api.pandaScan(parsed->scanUrl, parsed->ticket, parsed->game)).empty();
    if (stop_)
        return;
    if (!first)
    {
        emit result(int(ScanRet::FAILURE_1));
        return;
    }
    if (!options_.autoConfirm)
    {
        emit confirmationNeeded(int(bili ? GameType::Honkai3_BiliBili : parsed->game));
        std::unique_lock lock(wakeMutex_);
        wake_.wait(lock, [&] { return stop_ || decision_ != 0; });
        if (stop_ || decision_ != 1)
            return;
    }
    if (stop_)
        return;
    const auto uid = stringField(options_.account, "uid"), token = stringField(options_.account, "access_key"),
               mid = stringField(options_.account, "mid");
    const auto resultCode = bili ? api.scanConfirm(parsed->ticket, uid, token, stringField(options_.account, "name")) :
                                   (api.passportLogin(passport, token, mid, false) && !stop_ &&
                                            api.passportLogin(passport, token, mid, true) ?
                                        ScanRet::SUCCESS :
                                        ScanRet::FAILURE_2);
    if (!stop_)
        emit result(int(resultCode));
}
void Monitor::run()
{
    try
    {
        if (stopped())
            return;
        if (stringField(options_.account, "type") == "官服")
            scanHttp_ = prewarmedHttp(defaultHttp(), std::string(api::mhy::api_sdk), &stop_);
        QRScanner scanner;
        emit progress(QString("正在监视%1").arg(options_.live ? "直播间" : "屏幕"));
        if (options_.live)
            runLive(scanner);
        else
            runScreen(scanner);
    }
    catch (const std::exception&)
    {
        writeLog("monitor: unexpected capture/decode failure");
        if (!stop_)
            emit result(int(ScanRet::STREAMERROR));
    }
    scanHttp_.reset();
    writeLog("monitor: stopped");
}
void Monitor::runScreen(QRScanner& scanner)
{
    while (!stopped())
    {
        const auto started = ticks();
        auto frame = capturePrimaryScreen();
        if (!frame.empty())
        {
            cv::resize(frame, frame, { 1280, 720 }, 0, 0, cv::INTER_AREA);
            for (const auto& text : scanner.decode(frame))
            {
                handleQr(text);
                if (stopped())
                    break;
            }
        }
        pause(int(std::max<long long>(0, 200 - (ticks() - started))));
    }
}
void Monitor::runLive(QRScanner& scanner)
{
    LiveResolver resolver(defaultHttp(), &stop_);
    auto refresh = [&] {
        if (options_.room.empty())
            return LiveStreamStatus::NotLive;
        options_.stream = resolver.resolve(options_.platform, options_.room, options_.probe);
        if (options_.stream.status == LiveStreamStatus::Normal)
            emit progress("已重新连接直播间");
        return options_.stream.status;
    };
    const auto expiry = urlExpiry(options_.stream.link);
    if (expiry > 0 && expiry <= QDateTime::currentSecsSinceEpoch())
    {
        const auto status = refresh();
        if (status == LiveStreamStatus::NotLive || status == LiveStreamStatus::Absent)
        {
            if (!stop_)
                emit result(int(ScanRet::LIVESTOP));
            return;
        }
    }
    const auto code = monitorConnections(
        [&] { return stopped(); }, [&] { return consume(scanner); }, refresh,
        [&](int seconds) { return pause(seconds * 1000); },
        [&](int attempt, int seconds) {
            reconnectCount_ = attempt;
            writeLog("stream reconnect: attempt=" + std::to_string(attempt) + " delay=" + std::to_string(seconds));
            emit progress(QString("直播连接中断，%1 秒后重连（%2/10）").arg(seconds).arg(attempt));
        });
    if (code != ScanRet::UNKNOW && !stop_)
        emit result(int(code));
}
ConnectionEnd Monitor::consume(QRScanner& scanner)
{
    if (stopped())
        return ConnectionEnd::Stopped;
    AVFormatContext* format = avformat_alloc_context();
    if (!format)
        return ConnectionEnd::Fatal;
    format->interrupt_callback = { &Monitor::interrupt, this };
    AVDictionary* dictionary = nullptr;
    for (const auto& [k, v] : Headers{ { "max_delay", "0" },
                                       { "probesize", "32768" },
                                       { "analyzeduration", "1000000" },
                                       { "rw_timeout", "5000000" },
                                       { "fflags", "nobuffer" } })
        av_dict_set(&dictionary, k.c_str(), v.c_str(), 0);
    for (const auto& [k, v] : options_.stream.options)
        av_dict_set(&dictionary, k.c_str(), v.c_str(), 0);
    ioDeadline_ = ticks() + 8000;
    frameDeadline_ = 0;
    const int opened = avformat_open_input(&format, options_.stream.link.c_str(), nullptr, &dictionary);
    av_dict_free(&dictionary);
    if (opened < 0)
    {
        if (format)
            avformat_close_input(&format);
        return stopped() ? ConnectionEnd::Stopped : ConnectionEnd::Ended;
    }
    std::unique_ptr<AVFormatContext, void (*)(AVFormatContext*)> owner(
        format, [](AVFormatContext* p) { avformat_close_input(&p); });
    ioDeadline_ = ticks() + 8000;
    if (avformat_find_stream_info(format, nullptr) < 0)
        return stopped() ? ConnectionEnd::Stopped : ConnectionEnd::Ended;
    const AVCodec* decoder = nullptr;
    const int index = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (index < 0 || !decoder)
        return ConnectionEnd::Fatal;
    AVCodecContext* rawCodec = avcodec_alloc_context3(decoder);
    if (!rawCodec)
        return ConnectionEnd::Fatal;
    std::unique_ptr<AVCodecContext, void (*)(AVCodecContext*)> codec(
        rawCodec, [](AVCodecContext* p) { avcodec_free_context(&p); });
    if (avcodec_parameters_to_context(rawCodec, format->streams[index]->codecpar) < 0)
        return ConnectionEnd::Fatal;
    rawCodec->thread_count = 2;
    rawCodec->thread_type = FF_THREAD_SLICE;
    if (avcodec_open2(rawCodec, decoder, nullptr) < 0)
        return ConnectionEnd::Fatal;
    auto decoded = ownFrame(av_frame_alloc());
    AVPacket* rawPacket = av_packet_alloc();
    std::unique_ptr<AVPacket, void (*)(AVPacket*)> packet(rawPacket, [](AVPacket* p) { av_packet_free(&p); });
    if (!decoded || !rawPacket)
        return ConnectionEnd::Fatal;
    std::mutex mutex;
    std::condition_variable available;
    Frame latest;
    bool done = false;
    std::exception_ptr scanError;
    // A single replaceable frame avoids accumulating seconds of QR processing delay.
    std::thread scan([&] {
        SwsContext* scaler = nullptr;
        try
        {
            for (;;)
            {
                Frame frame;
                {
                    std::unique_lock lock(mutex);
                    available.wait(lock, [&] { return done || latest || stopped(); });
                    if (stopped() || (!latest && done))
                        break;
                    frame = std::move(latest);
                }
                int width = frame->width, height = frame->height;
                if (width >= height && height != 480 && height != 720)
                {
                    width = std::max(1, int(width / 1.5));
                    height = std::max(1, int(height / 1.5));
                }
                scaler = sws_getCachedContext(scaler, frame->width, frame->height, AVPixelFormat(frame->format), width,
                                              height, AV_PIX_FMT_BGR24, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
                if (!scaler)
                    throw std::runtime_error("frame conversion failed");
                cv::Mat image(height, width, CV_8UC3);
                uint8_t* output[] = { image.data };
                int stride[] = { int(image.step) };
                sws_scale(scaler, frame->data, frame->linesize, 0, frame->height, output, stride);
                ++scannedFrames_;
                for (const auto& text : scanner.decode(image))
                {
                    handleQr(text);
                    if (stopped())
                        break;
                }
            }
        }
        catch (...)
        {
            scanError = std::current_exception();
            halt_ = true;
        }
        if (scaler)
            sws_freeContext(scaler);
    });
    ioDeadline_ = 0;
    frameDeadline_ = ticks() + 20000;
    while (!stopped())
    {
        ioDeadline_ = ticks() + 8000;
        const int read = av_read_frame(format, rawPacket);
        if (read == AVERROR(EAGAIN))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (read < 0)
            break;
        if (rawPacket->stream_index == index)
        {
            const int sent = avcodec_send_packet(rawCodec, rawPacket);
            if (sent >= 0 || sent == AVERROR(EAGAIN))
            {
                while (avcodec_receive_frame(rawCodec, decoded.get()) >= 0 && !stopped())
                {
                    frameDeadline_ = ticks() + 20000;
                    ++decodedFrames_;
                    {
                        std::lock_guard lock(mutex);
                        latest = ownFrame(av_frame_clone(decoded.get()));
                    }
                    available.notify_one();
                    av_frame_unref(decoded.get());
                }
            }
        }
        av_packet_unref(rawPacket);
    }
    {
        std::lock_guard lock(mutex);
        done = true;
    }
    available.notify_all();
    scan.join();
    if (scanError)
        std::rethrow_exception(scanError);
    return stopped() ? ConnectionEnd::Stopped : ConnectionEnd::Ended;
}
