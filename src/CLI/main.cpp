#include "ConfigDate.h"
#include "CryptoKit.h"
#include "LiveStreamLink.h"
#include "LiveDiagnostics.h"
#include "MhyApi.hpp"
#include "Monitor.h"
#include "Paths.h"
#include "QRScanner.h"
#include "ScannerBase.hpp"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <QGuiApplication>
#include <QScreen>
#include <QThread>
#include <iostream>
#include <Windows.h>
extern "C"
{
#include <libavformat/avformat.h>
}
namespace
{
void print(const Json& value)
{
    std::cout << value.dump(2) << std::endl;
}
QString option(const QStringList& args, const QString& key, const QString& fallback = {})
{
    const int index = args.indexOf(key);
    return index >= 0 && index + 1 < args.size() ? args[index + 1] : fallback;
}
void restoreCliSession(const QStringList& args)
{
    restoreBiliSession();
    const auto path = option(args, "--cookie-file");
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Cannot read cookie file");
    auto bytes = file.readAll();
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes.remove(0, 3);
    const auto value = QString::fromUtf8(bytes).trimmed().toStdString();
    if (!safeCookie(value))
        throw std::runtime_error("Cookie must contain ASCII characters without line breaks");
    setBiliSession(value);
}
void report(const Json& data, const QStringList& args)
{
    const auto path = option(args, "--json");
    if (!path.isEmpty())
    {
        QFile file(path);
        const auto bytes = QByteArray::fromStdString(data.dump(2));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            throw std::runtime_error("Cannot write report");
    }
    print(data);
}
int selftest()
{
    QRScanner qr;
    Json result = { { "version", "2.0.0" },
                    { "language", "C++20" },
                    { "qt", qVersion() },
                    { "ffmpeg", av_version_info() },
                    { "home", Paths::home().toStdString() },
                    { "config", (Paths::configDir() + "/userinfo.json").toStdString() },
                    { "model_dir", Paths::models().toStdString() },
                    { "qr_backend", qr.backend() },
                    { "python_required", false } };
    bool models = true;
    for (const auto name : { "detect.prototxt", "detect.caffemodel", "sr.prototxt", "sr.caffemodel" })
        models &= QFile::exists(Paths::models() + "/" + name);
    result["models_present"] = models;
    auto capture = capturePrimaryScreen();
    result["capture"] = { { "width", capture.cols }, { "height", capture.rows } };
    print(result);
    return models && !capture.empty() ? 0 : 1;
}
}
int main(int argc, char** argv)
{
    SetConsoleOutputCP(CP_UTF8);
    QApplication app(argc, argv);
    app.setApplicationName("MHY_Scanner-cli");
    const auto args = app.arguments();
    if (args.size() < 2)
    {
        std::cout << "MHY_Scanner-cli selftest | doctor | accounts | check-accounts | decode <image>\n"
                     "  live-info <room> [--platform bili|douyin] [--no-probe]\n"
                     "  login-qrcode [--save qr.png] [--polls 30]\n"
                     "  capture <image.png> | monitor-file <video> [--seconds 5]\n"
                     "  monitor-live <room> [--platform bili|douyin] [--seconds 10] [--no-probe]\n"
                     "  live-probe <room> [--qn 10000] [--include-urls]\n"
                     "  latency-measure <room> [--qn N] [--seconds 10] [--repeats 1] [--limit 4]\n"
                     "  latency-offset <room> | latency-anchors <room> [--qn N] [--seconds 20]\n"
                     "  measure-file <video> [--seconds 10] | encode <text> <image.png>\n"
                     "  Live diagnostics accept --cookie-file <file> and --json <report.json>.\n";
        return 0;
    }
    try
    {
        const auto command = args[1];
        if (command == "selftest" || command == "doctor")
            return selftest();
        if (command == "accounts" || command == "check-accounts")
        {
            ConfigDate config;
            const auto data = config.snapshot();
            Json accounts = Json::array();
            MhyApi api;
            for (int i = 0; i < intValue(data["num"], 0); ++i)
            {
                const auto& a = data["account"][i];
                Json item = { { "row", i + 1 },
                              { "uid", stringField(a, "uid") },
                              { "name", stringField(a, "name") },
                              { "type", stringField(a, "type") },
                              { "note", stringField(a, "note") } };
                if (command == "check-accounts")
                {
                    const auto status = api.checkAccount(a);
                    item["status"] = status.status;
                }
                accounts.push_back(item);
            }
            print(accounts);
            return 0;
        }
        if (command == "decode")
        {
            if (args.size() < 3)
                return 2;
            auto image = readImage(args[2]);
            if (image.empty())
            {
                std::cerr << "Cannot read image\n";
                return 2;
            }
            QRScanner scanner;
            const auto values = scanner.decode(image);
            print(values);
            return values.empty() ? 1 : 0;
        }
        if (command == "capture")
        {
            if (args.size() < 3)
                return 2;
            auto frame = capturePrimaryScreen();
            if (frame.empty())
                return 1;
            QImage image(frame.data, frame.cols, frame.rows, int(frame.step), QImage::Format_BGR888);
            return image.save(args[2]) ? 0 : 1;
        }
        if (command == "encode")
        {
            if (args.size() < 4)
                return 2;
            return encodeQrImage(args[2].toStdString(), 600).save(args[3]) ? 0 : 1;
        }
        if (command == "measure-file")
        {
            if (args.size() < 3)
                return 2;
            const auto data = measureFile(QFileInfo(args[2]).absoluteFilePath().toStdString(),
                                          std::clamp(option(args, "--seconds", "10").toInt(), 1, 120));
            report(data, args);
            return data["ok"] == true ? 0 : 1;
        }
        if (command == "live-probe" || command == "latency-measure" || command == "latency-factors" ||
            command == "latency-offset" || command == "latency-anchors")
        {
            if (args.size() < 3)
                return 2;
            restoreCliSession(args);
            Json data;
            const auto room = args[2].toStdString();
            const int quality = std::clamp(option(args, "--qn", "0").toInt(), 0, 30000);
            const int seconds = std::clamp(option(args, "--seconds", "20").toInt(), 1, 120);
            if (command == "live-probe")
                data = inspectLive(room, quality, args.contains("--include-urls"));
            else if (command == "latency-measure" || command == "latency-factors")
                data = measureLive(room, quality, seconds, std::clamp(option(args, "--repeats", "1").toInt(), 1, 10),
                                   std::clamp(option(args, "--limit", "4").toInt(), 1, 24));
            else
                data = compareLive(room, quality, seconds, command == "latency-anchors");
            report(data, args);
            return intValue(field(data, "status"), 3) == 0 ? 0 : 1;
        }
        if (command == "live-info")
        {
            if (args.size() < 3)
                return 2;
            restoreCliSession(args);
            const auto platform =
                option(args, "--platform", "bili") == "douyin" ? LivePlatform::Douyin : LivePlatform::BiliBili;
            bool probe = !args.contains("--no-probe");
            if (probe)
            {
                ConfigDate config;
                probe = config.snapshot()["live_cdn_probe"] == true;
            }
            const auto info = LiveResolver().resolve(platform, args[2].toStdString(), probe);
            print({ { "status", int(info.status) },
                    { "url", info.link },
                    { "qn", info.qn },
                    { "kind", info.kind },
                    { "first_payload_ms", info.latencyMs } });
            return info.status == LiveStreamStatus::Normal ? 0 : 1;
        }
        if (command == "login-qrcode")
        {
            MhyApi api;
            const auto qr = api.createQr();
            if (qr.code != 0)
            {
                std::cerr << "Could not create QR login\n";
                return 1;
            }
            const auto path = option(args, "--save", "qr.png");
            if (!encodeQrImage(qr.url, 500).save(path))
                return 1;
            print({ { "image", QFileInfo(path).absoluteFilePath().toStdString() }, { "url", qr.url } });
            const int polls = option(args, "--polls", "0").toInt();
            for (int i = 0; i < polls; ++i)
            {
                QThread::msleep(1500);
                const auto result = api.queryQr(qr.ticket);
                if (result.state == LoginQRCodeState::Confirmed)
                {
                    ConfigDate config;
                    const auto& t = result.tokens;
                    const auto name = api.userName(t.aid);
                    const int row = config.addAccount({ { "uid", t.aid },
                                                        { "name", name.empty() ? t.aid : name },
                                                        { "type", "官服" },
                                                        { "access_key", t.token },
                                                        { "mid", t.mid },
                                                        { "note", "" } });
                    print({ { "status", "confirmed" }, { "row", row + 1 } });
                    return 0;
                }
                if (result.state == LoginQRCodeState::Expired)
                {
                    std::cerr << "QR expired\n";
                    return 1;
                }
            }
            return 0;
        }
        if (command == "monitor-file" || command == "monitor-live")
        {
            if (args.size() < 3)
                return 2;
            // Decoder smoke test: unknown account type cannot perform any account login.
            MonitorOptions options;
            options.live = true;
            options.account = { { "type", "测试" } };
            options.probe = false;
            if (command == "monitor-live")
            {
                restoreCliSession(args);
                options.room = args[2].toStdString();
                options.platform =
                    option(args, "--platform", "bili") == "douyin" ? LivePlatform::Douyin : LivePlatform::BiliBili;
                options.probe = !args.contains("--no-probe");
                options.stream = LiveResolver().resolve(options.platform, options.room, options.probe);
                if (options.stream.status != LiveStreamStatus::Normal)
                {
                    print({ { "status", int(options.stream.status) } });
                    return 1;
                }
            }
            else
                options.stream.link = QFileInfo(args[2]).absoluteFilePath().toStdString();
            Monitor worker(options);
            int result = 0;
            QObject::connect(&worker, &Monitor::result, &app, [&](int code) {
                result = code;
                app.quit();
            });
            QObject::connect(&worker, &QThread::finished, &app, &QApplication::quit);
            QTimer::singleShot(std::clamp(option(args, "--seconds", "10").toInt(), 1, 3600) * 1000, &app,
                               [&] { worker.stop(); });
            worker.start();
            app.exec();
            worker.stop();
            worker.wait();
            print({ { "result", result },
                    { "reconnects", worker.reconnectCount() },
                    { "decoded_frames", worker.decodedFrames() },
                    { "scanned_frames", worker.scannedFrames() } });
            return worker.decodedFrames() > 0 && worker.scannedFrames() > 0 ? 0 : 1;
        }
        std::cerr << "Unknown command\n";
        return 2;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
