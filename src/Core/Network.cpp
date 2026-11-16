#include "Network.h"
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>
#include <future>
#include <stdexcept>
namespace
{
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
HttpResponse sendQt(QNetworkAccessManager& manager, const HttpRequest& input, bool isolated = false)
{
    if (input.cancelled && *input.cancelled)
        return { 0, {}, {}, {}, "cancelled" };
    QUrl url(QString::fromStdString(input.url));
    QUrlQuery query(url);
    for (const auto& [k, v] : input.query)
        query.addQueryItem(QString::fromStdString(k), QString::fromStdString(v));
    url.setQuery(query);
    QNetworkRequest request(url);
    if (isolated)
    {
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    }
    request.setHeader(QNetworkRequest::UserAgentHeader, "MHY_Scanner/2.0");
    for (const auto& [k, v] : input.headers)
        request.setRawHeader(QByteArray::fromStdString(k), QByteArray::fromStdString(v));
    if (input.method == "POST" && !request.hasRawHeader("Content-Type"))
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QEventLoop loop;
    auto* reply = manager.sendCustomRequest(request, QByteArray::fromStdString(input.method),
                                            QByteArray::fromStdString(input.body));
    QByteArray bytes;
    bool gotPayload = false, tooLarge = false;
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        bytes += reply->read(input.firstPayloadOnly ? 1 : qint64(input.maxBytes + 1 - bytes.size()));
        if (input.firstPayloadOnly && !bytes.isEmpty())
        {
            gotPayload = true;
            reply->abort();
        }
        else if (size_t(bytes.size()) > input.maxBytes)
        {
            tooLarge = true;
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer timeout, cancellation;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
    timeout.start(input.timeoutMs);
    if (input.cancelled)
    {
        QObject::connect(&cancellation, &QTimer::timeout, reply, [&] {
            if (*input.cancelled)
                reply->abort();
        });
        cancellation.start(50);
    }
    if (!reply->isFinished())
        loop.exec();
    HttpResponse result;
    result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    result.body = bytes.toStdString();
    for (const auto& [k, v] : reply->rawHeaderPairs())
        result.headers[lower(k.toStdString())] = v.toStdString();
    QList<QNetworkCookie> cookies;
    if (isolated)
    {
        for (const auto& [key, value] : reply->rawHeaderPairs())
            if (key.compare("Set-Cookie", Qt::CaseInsensitive) == 0)
                cookies.append(QNetworkCookie::parseCookies(value));
    }
    else
        cookies = manager.cookieJar()->cookiesForUrl(url);
    for (const auto& c : cookies)
    {
        if (!result.cookies.empty())
            result.cookies += "; ";
        result.cookies += c.name().toStdString() + "=" + c.value().toStdString();
    }
    if (tooLarge)
        result.error = "response too large";
    else if (reply->error() != QNetworkReply::NoError && !gotPayload)
        result.error = reply->errorString().toStdString();
    delete reply;
    return result;
}
class QtHttp final : public HttpTransport
{
public:
    HttpResponse send(const HttpRequest& input) override
    {
        QNetworkAccessManager manager;
        return sendQt(manager, input);
    }
};

class WarmState final : public QObject
{
public:
    WarmState(QUrl origin, const std::atomic_bool* cancelled, QObject* parent) :
        QObject(parent), origin_(std::move(origin)), cancelled_(cancelled), manager_(this), timer_(this)
    {
        timer_.setInterval(40000);
        connect(&timer_, &QTimer::timeout, this, [this] { warm(); });
        timer_.start();
        warm();
    }
    HttpResponse send(const HttpRequest& request)
    {
        timer_.stop();
        // A stalled warmup must never delay a real QR request.
        if (warmup_)
            warmup_->abort();
        const auto result = sendQt(manager_, request, true);
        timer_.start();
        return result;
    }

private:
    void warm()
    {
        if (warmup_ || (cancelled_ && *cancelled_))
            return;
        QNetworkRequest request(origin_);
        request.setHeader(QNetworkRequest::UserAgentHeader, "MHY_Scanner/2.0");
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        auto* reply = manager_.get(request);
        warmup_ = reply;
        auto received = std::make_shared<qint64>(0);
        connect(reply, &QNetworkReply::readyRead, reply, [reply, received] {
            *received += reply->read(65537 - *received).size();
            if (*received > 65536)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (warmup_ == reply)
                warmup_.clear();
            reply->deleteLater();
        });
        QTimer::singleShot(4000, reply, [reply] {
            if (!reply->isFinished())
                reply->abort();
        });
    }
    QUrl origin_;
    const std::atomic_bool* cancelled_;
    QNetworkAccessManager manager_;
    QTimer timer_;
    QPointer<QNetworkReply> warmup_;
};
class WarmHttp final : public HttpTransport
{
public:
    WarmHttp(HttpTransport& fallback, QUrl origin, const std::atomic_bool* cancelled) :
        fallback_(fallback), origin_(std::move(origin)), context_(new QObject)
    {
        context_->moveToThread(&thread_);
        QObject::connect(&thread_, &QThread::finished, context_, &QObject::deleteLater);
        thread_.start();
        QMetaObject::invokeMethod(
            context_, [this, cancelled] { state_ = new WarmState(origin_, cancelled, context_); },
            Qt::QueuedConnection);
    }
    ~WarmHttp() override
    {
        QMetaObject::invokeMethod(
            context_,
            [this] {
                delete state_;
                state_ = nullptr;
            },
            Qt::BlockingQueuedConnection);
        thread_.quit();
        thread_.wait();
    }
    HttpResponse send(const HttpRequest& request) override
    {
        const QUrl url(QString::fromStdString(request.url));
        if (url.scheme() != origin_.scheme() || url.host() != origin_.host() || url.port() != origin_.port() ||
            !url.userInfo().isEmpty())
            return fallback_.send(request);
        if (request.cancelled && *request.cancelled)
            return { 0, {}, {}, {}, "cancelled" };
        auto promise = std::make_shared<std::promise<HttpResponse>>();
        auto future = promise->get_future();
        QMetaObject::invokeMethod(
            context_,
            [this, request, promise] {
                try
                {
                    promise->set_value(state_->send(request));
                }
                catch (...)
                {
                    promise->set_exception(std::current_exception());
                }
            },
            Qt::QueuedConnection);
        return future.get();
    }

private:
    HttpTransport& fallback_;
    QUrl origin_;
    QThread thread_;
    QObject* context_;
    WarmState* state_ = nullptr; // Accessed only by the network thread.
};
}
HttpTransport& defaultHttp()
{
    static QtHttp instance;
    return instance;
}
std::unique_ptr<HttpTransport>
prewarmedHttp(HttpTransport& fallback, const std::string& origin, const std::atomic_bool* cancelled)
{
    QUrl url(QString::fromStdString(origin));
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http") ||
        !url.userInfo().isEmpty())
        throw std::invalid_argument("Invalid warmup origin");
    url.setPath("/");
    url.setQuery(QString());
    url.setFragment(QString());
    return std::make_unique<WarmHttp>(fallback, url, cancelled);
}
std::string HttpResponse::header(std::string name) const
{
    name = lower(name);
    for (const auto& [k, v] : headers)
        if (lower(k) == name)
            return v;
    return {};
}
std::string urlParam(const std::string& url, const std::string& key)
{
    const QRegularExpression re("(?:[?&#/]|^)" + QRegularExpression::escape(QString::fromStdString(key)) + "=([^&#]*)");
    const auto match = re.match(QString::fromStdString(url));
    return match.hasMatch() ? QUrl::fromPercentEncoding(match.captured(1).toUtf8()).toStdString() : "";
}
Headers parseCookies(const std::string& cookie)
{
    Headers result;
    for (const auto& entry : QString::fromStdString(cookie).split(';'))
    {
        const auto split = entry.indexOf('=');
        if (split <= 0)
            continue;
        result.emplace(entry.left(split).trimmed().toStdString(), entry.mid(split + 1).trimmed().toStdString());
    }
    return result;
}
bool validUid(const std::string& uid)
{
    return !uid.empty() && std::all_of(uid.begin(), uid.end(), [](char c) { return c >= '0' && c <= '9'; });
}
bool safeCookie(const std::string& cookie)
{
    return std::all_of(cookie.begin(), cookie.end(), [](unsigned char c) { return c >= 32 && c < 127; });
}
