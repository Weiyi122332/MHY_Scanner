#include "BrowserView.h"
#include "Json.hpp"
#include "LiveStreamLink.h"
#include "Paths.h"
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>
#include <QDir>
#include <QDateTime>
#include <memory>
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
BrowserView::BrowserView(QString profile, QWidget* parent) : QWidget(parent), profile_(std::move(profile))
{
    setAttribute(Qt::WA_NativeWindow);
}
BrowserView::~BrowserView()
{
    if (controller_)
        controller_->Close();
}
void BrowserView::setUrl(const QString& url)
{
    url_ = url;
    html_.clear();
    navigate();
}
void BrowserView::setHtml(const QString& html)
{
    html_ = html;
    url_.clear();
    navigate();
}
void BrowserView::navigate()
{
    if (view_)
    {
        if (!url_.isEmpty())
            view_->Navigate(url_.toStdWString().c_str());
        else
            view_->NavigateToString(html_.toStdWString().c_str());
    }
}
void BrowserView::resizeBrowser()
{
    if (controller_)
    {
        RECT rect{};
        GetClientRect(reinterpret_cast<HWND>(winId()), &rect);
        controller_->put_Bounds(rect);
    }
}
void BrowserView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    resizeBrowser();
}
void BrowserView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (initializing_ || view_)
        return;
    initializing_ = true;
    QDir().mkpath(profile_);
    const QPointer<BrowserView> self(this);
    const auto status = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, QDir::toNativeSeparators(profile_).toStdWString().c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([self](HRESULT error,
                                                                                    ICoreWebView2Environment* env)
                                                                                 -> HRESULT {
            if (!self)
                return S_OK;
            if (FAILED(error) || !env)
            {
                emit self->failed("无法启动 WebView2，请安装 Microsoft Edge WebView2 Runtime。");
                return S_OK;
            }
            env->CreateCoreWebView2Controller(
                reinterpret_cast<HWND>(self->winId()),
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [self](HRESULT error, ICoreWebView2Controller* controller) -> HRESULT {
                        if (!self)
                        {
                            if (controller)
                                controller->Close();
                            return S_OK;
                        }
                        if (FAILED(error) || !controller)
                        {
                            emit self->failed("浏览器初始化失败，请关闭后重试。");
                            return S_OK;
                        }
                        self->controller_ = controller;
                        controller->get_CoreWebView2(&self->view_);
                        self->resizeBrowser();
                        ComPtr<ICoreWebView2Settings> settings;
                        self->view_->get_Settings(&settings);
                        if (settings)
                        {
                            settings->put_IsStatusBarEnabled(FALSE);
                            settings->put_AreDevToolsEnabled(FALSE);
                        }
                        ComPtr<ICoreWebView2_2> extended;
                        if (SUCCEEDED(self->view_.As(&extended)))
                            extended->get_CookieManager(&self->cookies_);
                        EventRegistrationToken token{};
                        self->view_->add_WebMessageReceived(
                            Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                [self](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                    if (!self)
                                        return S_OK;
                                    LPWSTR raw = nullptr;
                                    if (SUCCEEDED(args->get_WebMessageAsJson(&raw)) && raw)
                                    {
                                        const auto json = QString::fromWCharArray(raw);
                                        CoTaskMemFree(raw);
                                        emit self->message(json);
                                    }
                                    return S_OK;
                                })
                                .Get(),
                            &token);
                        self->view_->add_NewWindowRequested(
                            Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                [self](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                                    args->put_Handled(TRUE);
                                    LPWSTR uri = nullptr;
                                    if (self && SUCCEEDED(args->get_Uri(&uri)) && uri)
                                    {
                                        self->view_->Navigate(uri);
                                        CoTaskMemFree(uri);
                                    }
                                    return S_OK;
                                })
                                .Get(),
                            &token);
                        self->navigate();
                        emit self->ready();
                        return S_OK;
                    })
                    .Get());
            return S_OK;
        }).Get());
    if (FAILED(status))
        emit failed("WebView2 Runtime 不可用，请安装后重新打开此窗口。");
}
void BrowserView::readBiliCookie()
{
    if (!cookies_ || readingCookies_)
        return;
    readingCookies_ = true;
    QPointer<BrowserView> self(this);
    const auto status = cookies_->GetCookies(
        L"https://live.bilibili.com/",
        Callback<ICoreWebView2GetCookiesCompletedHandler>([self](HRESULT error,
                                                                 ICoreWebView2CookieList* list) -> HRESULT {
            if (!self)
                return S_OK;
            self->readingCookies_ = false;
            if (FAILED(error) || !list)
                return S_OK;
            UINT count = 0;
            list->get_Count(&count);
            for (UINT i = 0; i < count; ++i)
            {
                ComPtr<ICoreWebView2Cookie> cookie;
                list->GetValueAtIndex(i, &cookie);
                if (!cookie)
                    continue;
                auto text = [&](auto get) {
                    LPWSTR value = nullptr;
                    (cookie.Get()->*get)(&value);
                    QString result = value ? QString::fromWCharArray(value) : QString();
                    CoTaskMemFree(value);
                    return result;
                };
                const auto name = text(&ICoreWebView2Cookie::get_Name),
                           domain = text(&ICoreWebView2Cookie::get_Domain).toLower(),
                           path = text(&ICoreWebView2Cookie::get_Path);
                if (name != "SESSDATA" || (domain != ".bilibili.com" && domain != "bilibili.com") || path != "/")
                    continue;
                const auto value = text(&ICoreWebView2Cookie::get_Value);
                double expiry = 0;
                BOOL session = FALSE;
                cookie->get_Expires(&expiry);
                cookie->get_IsSession(&session);
                if (!value.isEmpty() && (session || expiry > QDateTime::currentSecsSinceEpoch()))
                {
                    emit self->session(value, session ? 0 : qint64(expiry));
                    return S_OK;
                }
            }
            emit self->session("", 0);
            return S_OK;
        }).Get());
    if (FAILED(status))
        readingCookies_ = false;
}
void BrowserView::clearCookies()
{
    if (cookies_)
        cookies_->DeleteAllCookies();
}
GeeTestDialog::GeeTestDialog(const std::string& gt, const std::string& challenge, QWidget* parent) : QDialog(parent)
{
    setWindowTitle("请完成验证");
    resize(430, 480);
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    auto* status = new QLabel("正在加载验证码…", this);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto* view = new BrowserView(Paths::configDir() + "/Captcha/WebView2", this);
    layout->addWidget(view, 1);
    const auto params = Json{ { "protocol", "https://" }, { "gt", gt },          { "challenge", challenge },
                              { "new_captcha", true },    { "product", "bind" }, { "api_server", "api.geetest.com" } }
                            .dump();
    const auto html = "<html><meta charset='utf-8'><body><p>请完成极验验证</p><script "
                      "src='https://static.geetest.com/static/js/gt.0.5.2.js'></script><script>initGeetest(" +
                      params +
                      ",function(c){c.onReady(function(){c.verify();});c.onSuccess(function(){chrome.webview."
                      "postMessage(c.getValidate());});});</script></body></html>";
    view->setHtml(QString::fromStdString(html));
    connect(view, &BrowserView::failed, status, &QLabel::setText);
    connect(view, &BrowserView::ready, status, [status] { status->setText("请完成下方验证"); });
    connect(view, &BrowserView::message, this, [this](const QString& payload) {
        const auto data = parseJson(payload.toStdString());
        if (stringField(data, "geetest_validate").empty() || stringField(data, "geetest_challenge").empty())
            return;
        emit validated(payload);
        accept();
    });
}
BiliLiveDialog::BiliLiveDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle("B 站直播登录");
    resize(960, 660);
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    auto* label = new QLabel(biliCookie().empty() ? "请在下方 B 站页面登录" : "已保存 B 站直播登录态", this);
    layout->addWidget(label);
    auto* view = new BrowserView(Paths::configDir() + "/BilibiliLive/WebView2", this);
    layout->addWidget(view, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* forget = buttons->addButton("清除本地登录", QDialogButtonBox::ResetRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* timer = new QTimer(this);
    timer->setInterval(1200);
    connect(timer, &QTimer::timeout, view, &BrowserView::readBiliCookie);
    connect(view, &BrowserView::ready, timer, qOverload<>(&QTimer::start));
    connect(view, &BrowserView::failed, label, &QLabel::setText);
    auto previous = std::make_shared<QString>();
    auto observed = std::make_shared<bool>(false);
    connect(view, &BrowserView::session, this, [label, previous, observed](const QString& value, qint64 expiry) {
        if (value.isEmpty())
        {
            if (*observed)
            {
                clearBiliSession();
                label->setText("登录态已清除");
                previous->clear();
            }
            return;
        }
        *observed = true;
        if (value == *previous)
            return;
        if (saveBiliSession(value.toStdString(), expiry))
        {
            *previous = value;
            label->setText("已获取并保存 B 站直播登录态");
        }
        else
            label->setText("登录态保存失败，请检查配置目录");
    });
    connect(forget, &QPushButton::clicked, this, [this, view, timer] {
        timer->stop();
        view->clearCookies();
        clearBiliSession();
        reject();
    });
    view->setUrl("https://passport.bilibili.com/login");
}
