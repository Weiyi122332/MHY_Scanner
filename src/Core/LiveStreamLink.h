#pragma once
#include "Network.h"
#include <optional>
#include <tuple>
#include <vector>
enum class LiveStreamStatus
{
    Normal = 0,
    Absent = 1,
    NotLive = 2,
    Error = 3
};
enum class LivePlatform
{
    Douyin = 0,
    BiliBili = 1
};
struct BiliCandidate
{
    std::string url, protocol, format, codec;
    int qn = 0, width = 0, height = 0;
    bool backup = false;
};
struct LiveStreamInfo
{
    LiveStreamStatus status = LiveStreamStatus::Error;
    std::string link;
    Headers options;
    int qn = 0;
    std::string kind;
    double latencyMs = -1;
};
struct BiliInspection
{
    LiveStreamStatus status = LiveStreamStatus::Error;
    std::string room;
    std::vector<int> qualities;
    std::vector<BiliCandidate> candidates;
};
std::string normalizeBiliRoom(const std::string& text);
std::string cdnHost(const std::string& url);
bool isP2pCdn(const std::string& url);
std::vector<BiliCandidate> collectCandidates(const Json& info);
std::vector<int> acceptedQualities(const Json& info);
std::tuple<int, int, int, int, int> candidateRank(const BiliCandidate& candidate);
std::optional<BiliCandidate> selectCandidate(const std::vector<BiliCandidate>& candidates,
                                             const std::map<std::string, double>& latency = {});
std::string douyinStreamLink(const Json& room);
void setBiliSession(const std::string& cookie, long long expires = 0);
std::string biliCookie();
void restoreBiliSession();
bool saveBiliSession(const std::string& value, long long expires);
void clearBiliSession();
class LiveResolver
{
public:
    explicit LiveResolver(HttpTransport& http = defaultHttp(), const std::atomic_bool* stop = nullptr) :
        http_(http), stop_(stop)
    {
    }
    LiveStreamInfo resolve(LivePlatform platform, const std::string& room, bool probe = true);
    BiliInspection inspectBili(const std::string& room, int quality = 0);

private:
    HttpResponse get(const std::string& url, Headers query = {}, Headers headers = {}, int timeout = 12000);
    LiveStreamInfo bilibili(const std::string& room, bool probe);
    LiveStreamInfo douyin(const std::string& room);
    std::map<std::string, double> probeNodes(const std::vector<BiliCandidate>& candidates);
    std::string douyinCookie();
    HttpTransport& http_;
    const std::atomic_bool* stop_;
};
