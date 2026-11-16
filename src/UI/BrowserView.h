#pragma once
#include <QWidget>
#include <QDialog>
#include <QTimer>
#include <QString>
#include <Windows.h>
#include <objbase.h>
#include <wrl.h>
#include <WebView2.h>
#include <string>
class BrowserView final : public QWidget
{
    Q_OBJECT
public:
    explicit BrowserView(QString profile, QWidget* parent = nullptr);
    ~BrowserView() override;
    void setUrl(const QString& url);
    void setHtml(const QString& html);
    void readBiliCookie();
    void clearCookies();
signals:
    void message(const QString& json);
    void failed(const QString& error);
    void ready();
    void session(const QString& value, qint64 expiry);

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void resizeBrowser();
    void navigate();
    QString profile_, url_, html_;
    bool initializing_ = false, readingCookies_ = false;
    Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
    Microsoft::WRL::ComPtr<ICoreWebView2> view_;
    Microsoft::WRL::ComPtr<ICoreWebView2CookieManager> cookies_;
};
class GeeTestDialog final : public QDialog
{
    Q_OBJECT
public:
    GeeTestDialog(const std::string& gt, const std::string& challenge, QWidget* parent);
signals:
    void validated(const QString& json);
};
class BiliLiveDialog final : public QDialog
{
    Q_OBJECT
public:
    explicit BiliLiveDialog(QWidget* parent);
};
