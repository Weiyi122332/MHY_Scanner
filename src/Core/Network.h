#pragma once
#include "Json.hpp"
#include <atomic>
#include <map>
#include <memory>
#include <string>
using Headers = std::map<std::string, std::string>;
struct HttpRequest
{
    std::string method = "GET", url, body;
    Headers headers, query;
    int timeoutMs = 12000;
    size_t maxBytes = 4 * 1024 * 1024;
    bool firstPayloadOnly = false;
    const std::atomic_bool* cancelled = nullptr;
};
struct HttpResponse
{
    int status = 0;
    std::string body;
    Headers headers;
    std::string cookies, error;
    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
    Json json() const { return ok() ? parseJson(body) : Json(); }
    std::string header(std::string name) const;
};
class HttpTransport
{
public:
    virtual ~HttpTransport() = default;
    virtual HttpResponse send(const HttpRequest& request) = 0;
};
HttpTransport& defaultHttp();
// Owns a network thread and warms only this origin. Other origins use fallback.
// Requests share connections, never implicit cookies or authentication state.
std::unique_ptr<HttpTransport>
prewarmedHttp(HttpTransport& fallback, const std::string& origin, const std::atomic_bool* cancelled = nullptr);
std::string urlParam(const std::string& url, const std::string& key);
Headers parseCookies(const std::string& cookie);
bool validUid(const std::string& uid);
bool safeCookie(const std::string& cookie);
