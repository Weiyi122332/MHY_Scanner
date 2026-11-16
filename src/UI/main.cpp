#include "WindowMain.h"
#include "WindowLogin.h"
#include "BrowserView.h"
#include "Paths.h"
#include "LiveStreamLink.h"
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QStyleFactory>
#include <QThreadPool>
#include <QTimer>
#include <QTranslator>
#include <QLibraryInfo>
#include <Windows.h>
#include <objbase.h>
#include <memory>
class ScannerApplication : public QApplication
{
public:
    using QApplication::QApplication;
    bool notify(QObject* receiver, QEvent* event) override
    {
        try
        {
            return QApplication::notify(receiver, event);
        }
        catch (const std::exception&)
        {
            writeLog("UI action failed");
            QMessageBox::warning(activeWindow(), "错误", "操作未完成，请检查配置目录与日志。");
            return false;
        }
    }
};
int main(int argc, char** argv)
{
    ScannerApplication app(argc, argv);
    app.setApplicationName("MHY_Scanner");
    app.setApplicationVersion("2.0.0");
    QTranslator translator;
    if (translator.load(app.applicationDirPath() + "/translations/qtbase_zh_CN.qm") ||
        translator.load("qtbase_zh_CN", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&translator);
    app.setFont(QFont("Microsoft YaHei", 9));
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#f5f6f8"));
    palette.setColor(QPalette::WindowText, Qt::black);
    palette.setColor(QPalette::Base, Qt::white);
    palette.setColor(QPalette::AlternateBase, QColor("#f1f4f7"));
    palette.setColor(QPalette::Text, QColor("#20242b"));
    palette.setColor(QPalette::Button, QColor("#f3f4f6"));
    palette.setColor(QPalette::ButtonText, QColor("#20242b"));
    palette.setColor(QPalette::Highlight, QColor("#c9ddf5"));
    palette.setColor(QPalette::HighlightedText, QColor("#182d45"));
    app.setPalette(palette);
    palette.setColor(QPalette::Link, QColor("#2464a6"));
    palette.setColor(QPalette::LinkVisited, QColor("#5a4896"));
    app.setPalette(palette);
    QThreadPool::globalInstance()->setMaxThreadCount(4);
    const auto args = app.arguments();
    const bool offline = args.contains("--offline");
    const bool browserTest = args.contains("--browser-test");
    const bool smoke = args.contains("--smoke-test") || browserTest;
    QLocalServer server;
    if (!smoke)
    {
        QLocalSocket existing;
        existing.connectToServer("MHY_Scanner.Native.v2");
        if (existing.waitForConnected(200))
        {
            existing.write("activate");
            existing.waitForBytesWritten(200);
            return 0;
        }
        server.listen("MHY_Scanner.Native.v2");
    }
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::unique_ptr<ConfigDate> config;
    try
    {
        config = std::make_unique<ConfigDate>();
    }
    catch (const std::exception&)
    {
        const auto path = Paths::configDir() + "/userinfo.json";
        if (QMessageBox::question(nullptr, "配置错误", "配置文件无法读取。备份原文件并重置为空？") != QMessageBox::Yes)
            return 1;
        const auto backup = path + ".broken-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        if (!QFile::copy(path, backup))
        {
            QMessageBox::critical(nullptr, "错误", "备份失败，原配置未修改。");
            return 1;
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return 1;
        file.write(QByteArray::fromStdString(ConfigDate::defaults().dump(4)));
        file.close();
        try
        {
            config = std::make_unique<ConfigDate>();
        }
        catch (...)
        {
            return 1;
        }
    }
    restoreBiliSession();
    int code = 0;
    {
        WindowMain window(*config, offline);
        window.show();
        QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
            while (auto* client = server.nextPendingConnection())
            {
                client->deleteLater();
            }
            window.activate();
        });
        if (browserTest)
        {
            const int index = args.indexOf("--browser-test");
            const auto directory = args.value(index + 1, Paths::home() + "/smoke");
            QDir().mkpath(directory);
            auto* browser = new BrowserView(Paths::configDir() + "/BrowserTest", &window);
            browser->setWindowFlags(Qt::Window);
            browser->resize(520, 300);
            auto done = std::make_shared<bool>(false);
            auto finish = [browser, directory, done](bool ok, const QString& message) {
                if (*done)
                    return;
                *done = true;
                browser->grab().save(directory + "/browser.png");
                QFile file(directory + "/browser.json");
                if (file.open(QIODevice::WriteOnly))
                    file.write(
                        QByteArray::fromStdString(Json{ { "ok", ok }, { "message", message.toStdString() } }.dump()));
                QApplication::exit(ok ? 0 : 1);
            };
            QObject::connect(browser, &BrowserView::message, &window, [finish](const QString& message) {
                finish(parseJson(message.toStdString())["status"] == "ok", message);
            });
            QObject::connect(browser, &BrowserView::failed, &window,
                             [finish](const QString& message) { finish(false, message); });
            browser->setHtml("<html><meta charset='utf-8'><body><h2>浏览器组件正常</h2><p>WebView2 C++ "
                             "消息通道测试</p><script>setTimeout(()=>chrome.webview.postMessage({status:'ok'}),800);</"
                             "script></body></html>");
            browser->show();
            QTimer::singleShot(20000, &window, [finish] { finish(false, "WebView2 initialization timed out"); });
        }
        else if (smoke)
        {
            const int index = args.indexOf("--smoke-test");
            const auto directory = index + 1 < args.size() ? args[index + 1] : Paths::home() + "/smoke";
            QDir().mkpath(directory);
            QTimer::singleShot(500, &window, [&window, directory] {
                window.grab().save(directory + "/main.png");
                auto* login = new WindowLogin(&window, true);
                login->show();
                QTimer::singleShot(400, login, [login, directory] {
                    login->grab().save(directory + "/login.png");
                    QFile result(directory + "/smoke.json");
                    if (result.open(QIODevice::WriteOnly))
                        result.write("{\"main_window\":true,\"login_tabs\":4}");
                    login->close();
                    QApplication::quit();
                });
            });
        }
        code = app.exec();
    }
    QThreadPool::globalInstance()->waitForDone();
    if (SUCCEEDED(com))
        CoUninitialize();
    return code;
}
