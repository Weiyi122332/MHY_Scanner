#pragma once
#include "ApiDefs.hpp"
#include "Json.hpp"
#include "LiveStreamLink.h"
#include "QRScanner.h"
#include "StreamRetry.hpp"
#include <QThread>
#include <atomic>
#include <condition_variable>
#include <mutex>
struct MonitorOptions
{
    Json account;
    bool live = false, autoConfirm = false, probe = true;
    LivePlatform platform = LivePlatform::BiliBili;
    std::string room;
    LiveStreamInfo stream;
};
class Monitor final : public QThread
{
    Q_OBJECT
public:
    explicit Monitor(MonitorOptions options, QObject* parent = nullptr);
    ~Monitor() override;
    void stop();
    void approve(bool yes);
    bool stopping() const { return stop_.load(); }
    int reconnectCount() const { return reconnectCount_; }
    int decodedFrames() const { return decodedFrames_; }
    int scannedFrames() const { return scannedFrames_; }
    static long long urlExpiry(const std::string& url);
signals:
    void result(int code);
    void confirmationNeeded(int game);
    void progress(const QString& message);

protected:
    void run() override;

private:
    bool stopped() const { return stop_ || halt_; }
    bool pause(int milliseconds);
    void handleQr(const std::string& text);
    void runScreen(QRScanner& scanner);
    void runLive(QRScanner& scanner);
    ConnectionEnd consume(QRScanner& scanner);
    static int interrupt(void* self);
    MonitorOptions options_;
    std::unique_ptr<HttpTransport> scanHttp_;
    std::atomic_bool stop_{ false }, halt_{ false };
    std::atomic_llong ioDeadline_{ 0 }, frameDeadline_{ 0 };
    std::atomic_int decision_{ 0 }, reconnectCount_{ 0 };
    std::atomic_int decodedFrames_{ 0 }, scannedFrames_{ 0 };
    std::condition_variable wake_;
    std::mutex wakeMutex_;
};
