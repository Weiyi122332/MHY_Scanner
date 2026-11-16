#include "Network.h"
#include <QCoreApplication>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QPointer>
#include <chrono>
#include <future>
#include <mutex>
#include <iostream>
#include <stdexcept>

#define CHECK(x)                          \
    do                                    \
    {                                     \
        if (!(x))                         \
            throw std::runtime_error(#x); \
    } while (false)
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
class Server final : public QThread
{
public:
    explicit Server(int rootDelay = 0) : rootDelay_(rootDelay)
    {
        auto port = started_.get_future();
        start();
        port_ = port.get();
        if (!port_)
        {
            quit();
            wait();
            throw std::runtime_error("listen failed");
        }
    }
    ~Server() override
    {
        quit();
        wait();
    }
    std::string origin() const { return "http://127.0.0.1:" + std::to_string(port_); }
    std::vector<QByteArray> requests()
    {
        std::lock_guard lock(mutex_);
        return requests_;
    }
    bool awaitRequests(int n)
    {
        const auto start = Clock::now();
        while (elapsed(start) < 2000)
        {
            if (requests().size() >= size_t(n))
                return true;
            QThread::msleep(5);
        }
        return false;
    }
    std::atomic_int connections{ 0 };

protected:
    void run() override
    {
        QTcpServer server;
        QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (auto* socket = server.nextPendingConnection())
            {
                ++connections;
                auto data = std::make_shared<QByteArray>();
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, data] {
                    *data += socket->readAll();
                    for (;;)
                    {
                        const auto end = data->indexOf("\r\n\r\n");
                        if (end < 0)
                            return;
                        int length = 0;
                        for (auto line : data->left(end).split('\n'))
                            if (line.toLower().startsWith("content-length:"))
                                length = line.mid(15).trimmed().toInt();
                        if (data->size() < end + 4 + length)
                            return;
                        const auto request = data->left(end + 4 + length);
                        data->remove(0, end + 4 + length);
                        {
                            std::lock_guard lock(mutex_);
                            requests_.push_back(request);
                        }
                        const auto path = request.split(' ').value(1);
                        const int delay = path == "/slow" ? 1500 : path == "/" ? rootDelay_ : 0;
                        const auto body = path == "/large" ? QByteArray(8192, 'x') : QByteArray("{\"ok\":true}");
                        auto respond = [socket, body] {
                            socket->write(
                                "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                                "\r\nConnection: keep-alive\r\nSet-Cookie: previous=must_not_leak; Path=/\r\n\r\n" +
                                body);
                        };
                        if (delay)
                            QTimer::singleShot(delay, socket, respond);
                        else
                            respond();
                    }
                });
            }
        });
        const bool listening = server.listen(QHostAddress::LocalHost, 0);
        started_.set_value(listening ? server.serverPort() : 0);
        if (listening)
            exec();
    }

private:
    int rootDelay_;
    quint16 port_ = 0;
    std::promise<quint16> started_;
    std::mutex mutex_;
    std::vector<QByteArray> requests_;
};
class Fallback final : public HttpTransport
{
public:
    int calls = 0;
    HttpResponse send(const HttpRequest&) override
    {
        ++calls;
        return { 299, "fallback" };
    }
};
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    int passed = 0, failed = 0;
    auto run = [&](const char* name, auto test) {
        try
        {
            test();
            ++passed;
            std::cout << "PASS " << name << '\n';
        }
        catch (const std::exception& e)
        {
            ++failed;
            std::cerr << "FAIL " << name << ": " << e.what() << '\n';
        }
    };
    run("connection reuse and per-request credential isolation", [] {
        Server server;
        Fallback fallback;
        auto transport = prewarmedHttp(fallback, server.origin());
        CHECK(server.awaitRequests(1));
        QThread::msleep(30);
        HttpRequest first{ "POST",
                           server.origin() + "/first",
                           "first-body",
                           { { "Cookie", "account=A" }, { "Authorization", "Bearer A" } } };
        CHECK(transport->send(first).ok());
        HttpRequest second{ "POST", server.origin() + "/second", "second-body", { { "Cookie", "account=B" } } };
        CHECK(transport->send(second).ok());
        CHECK(transport->send({ "GET", server.origin() + "/third" }).ok());
        auto requests = server.requests();
        CHECK(requests.size() == 4);
        CHECK(server.connections == 1);
        CHECK(requests[1].contains("account=A"));
        CHECK(requests[2].contains("account=B"));
        CHECK(!requests[2].contains("account=A"));
        CHECK(!requests[2].contains("Bearer A"));
        CHECK(!requests[2].contains("previous="));
        CHECK(requests[2].endsWith("second-body"));
        CHECK(!requests[3].toLower().contains("cookie:"));
        CHECK(!requests[3].contains("second-body"));
        CHECK(fallback.calls == 0);
    });
    run("passport and unrelated origins keep independent transport", [] {
        Server server;
        Fallback fallback;
        auto transport = prewarmedHttp(fallback, server.origin());
        CHECK(transport->send({ "POST", "https://passport-api.mihoyo.com/scanQRLogin" }).status == 299);
        CHECK(transport->send({ "GET", "http://localhost:" + std::to_string(1) + "/" }).status == 299);
        CHECK(fallback.calls == 2);
    });
    run("stalled prewarm never blocks construction or actual request", [] {
        Server server(1500);
        const auto start = Clock::now();
        auto transport = prewarmedHttp(defaultHttp(), server.origin());
        CHECK(elapsed(start) < 500);
        CHECK(server.awaitRequests(1));
        const auto real = Clock::now();
        CHECK(transport->send({ "POST", server.origin() + "/actual", "body" }).ok());
        CHECK(elapsed(real) < 700);
        const auto shutdown = Clock::now();
        transport.reset();
        CHECK(elapsed(shutdown) < 500);
    });
    run("request cancellation and bounded response", [] {
        Server server;
        auto transport = prewarmedHttp(defaultHttp(), server.origin());
        std::atomic_bool cancelled{ false };
        HttpRequest request{ "GET", server.origin() + "/slow" };
        request.cancelled = &cancelled;
        auto task = std::async(std::launch::async, [&] { return transport->send(request); });
        QThread::msleep(80);
        cancelled = true;
        CHECK(task.wait_for(std::chrono::milliseconds(500)) == std::future_status::ready);
        CHECK(!task.get().ok());
        request = { "GET", server.origin() + "/large" };
        request.maxBytes = 32;
        const auto large = transport->send(request);
        CHECK(large.error == "response too large");
        CHECK(large.body.size() <= 33);
        CHECK(transport->send({ "GET", server.origin() + "/after" }).ok());
    });
    run("timeout and early shutdown", [] {
        Server server(1500);
        auto transport = prewarmedHttp(defaultHttp(), server.origin());
        CHECK(server.awaitRequests(1));
        HttpRequest request{ "GET", server.origin() + "/slow" };
        request.timeoutMs = 80;
        const auto start = Clock::now();
        CHECK(!transport->send(request).ok());
        CHECK(elapsed(start) < 500);
        transport.reset();
        const int before = int(server.requests().size());
        const auto shutdown = Clock::now();
        transport = prewarmedHttp(defaultHttp(), server.origin());
        CHECK(server.awaitRequests(before + 1));
        transport.reset();
        CHECK(elapsed(shutdown) < 500);
    });
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
