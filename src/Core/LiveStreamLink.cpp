#include "LiveStreamLink.h"
#include "Paths.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <Windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <future>
#include <limits>
#include <mutex>
#include <set>
namespace
{
const std::string userAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/126.0.0.0 Safari/537.36";
Headers biliHeaders(const std::string& room)
{
    return { { "User-Agent", userAgent },
             { "Referer", "https://live.bilibili.com/" + room },
             { "Origin", "https://live.bilibili.com" },
             { "Accept", "application/json, text/plain, */*" } };
}
const Json& streams(const Json& info)
{
    return field(field(field(field(info, "data"), "playurl_info"), "playurl"), "stream");
}
std::mutex sessionMutex;
std::string sessionCookie;
long long sessionExpiry = 0;
QString sessionPath()
{
    return Paths::configDir() + "/BilibiliLive/PlaybackSession.dat";
}
bool numericRoom(const std::string& room)
{
    return validUid(room) && room.size() <= 24;
}
int priority(const std::string& text, std::initializer_list<const char*> values)
{
    int rank = int(values.size());
    for (auto value : values)
    {
        if (text == value)
            return rank;
        --rank;
    }
    return 0;
}
}
void setBiliSession(const std::string& cookie, long long expires)
{
    const std::lock_guard lock(sessionMutex);
    sessionCookie = safeCookie(cookie) ? cookie : "";
    sessionExpiry = expires;
}
std::string biliCookie()
{
    const std::lock_guard lock(sessionMutex);
    const auto cookie =
        !sessionCookie.empty() && (sessionExpiry == 0 || sessionExpiry > QDateTime::currentSecsSinceEpoch()) ?
            sessionCookie :
            qEnvironmentVariable("MHY_SCANNER_BILI_COOKIE").trimmed().toStdString();
    return safeCookie(cookie) ? cookie : "";
}
bool saveBiliSession(const std::string& value, long long expires)
{
    if (value.empty() || !safeCookie(value))
        return false;
    const auto payload = Json::array({ value, expires == 0 ? Json() : Json(expires) }).dump();
    DATA_BLOB input{ DWORD(payload.size()), reinterpret_cast<BYTE*>(const_cast<char*>(payload.data())) }, output{};
    if (!CryptProtectData(&input, L"MHY Scanner Bilibili Live", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &output))
        return false;
    QDir().mkpath(Paths::configDir() + "/BilibiliLive");
    QSaveFile file(sessionPath());
    const bool ok = file.open(QIODevice::WriteOnly) &&
                    file.write(reinterpret_cast<char*>(output.pbData), output.cbData) == output.cbData && file.commit();
    LocalFree(output.pbData);
    if (ok)
        setBiliSession("SESSDATA=" + value, expires);
    return ok;
}
void restoreBiliSession()
{
    QFile file(sessionPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    auto bytes = file.readAll();
    DATA_BLOB input{ DWORD(bytes.size()), reinterpret_cast<BYTE*>(bytes.data()) }, output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
    {
        writeLog("bili session: could not decrypt");
        return;
    }
    const auto data = parseJson(std::string(reinterpret_cast<char*>(output.pbData), output.cbData));
    LocalFree(output.pbData);
    if (!data.is_array() || data.size() != 2 || !data[0].is_string())
        return;
    const auto value = data[0].get<std::string>();
    const auto expiry = intValue(data[1], 0);
    if (expiry != 0 && expiry <= QDateTime::currentSecsSinceEpoch())
        return;
    if (safeCookie(value) && !value.empty())
        setBiliSession("SESSDATA=" + value, expiry);
}
void clearBiliSession()
{
    setBiliSession("");
    QFile::remove(sessionPath());
}
std::string normalizeBiliRoom(const std::string& input)
{
    const auto text = QString::fromStdString(input).trimmed();
    for (const auto pattern : { "live\\.bilibili\\.com/(?:blanc/)?(\\d+)", "[?&](?:room_id|id)=(\\d+)" })
    {
        const auto match = QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption).match(text);
        if (match.hasMatch())
            return match.captured(1).toStdString();
    }
    return text.toStdString();
}
std::string cdnHost(const std::string& url)
{
    return QUrl(QString::fromStdString(url)).host().toLower().toStdString();
}
bool isP2pCdn(const std::string& url)
{
    const auto host = cdnHost(url);
    for (const auto pattern : { "302ppio", "302kodo", ".mcdn.bilivideo", "szbdyd.com", ".nexusedgeio.com",
                                ".ahdohpiechei.com", "upos-sz-mirror14b.bilivideo.com" })
        if (host.find(pattern) != std::string::npos)
            return true;
    return host.substr(0, host.find('.')).find("302") != std::string::npos;
}
std::vector<BiliCandidate> collectCandidates(const Json& info)
{
    std::vector<BiliCandidate> out;
    for (const auto& stream : streams(info))
        for (const auto& fmt : field(stream, "format"))
            for (const auto& codec : field(fmt, "codec"))
            {
                const auto base = stringField(codec, "base_url");
                const auto& media = field(codec, "media_info");
                int index = 0;
                for (const auto& node : field(codec, "url_info"))
                {
                    const auto host = stringField(node, "host"), extra = stringField(node, "extra");
                    if (!host.empty() && !base.empty())
                    {
                        const auto url = host + base + extra;
                        const auto scheme = QUrl(QString::fromStdString(url)).scheme();
                        if (scheme == "https" || scheme == "http")
                            out.push_back({ url, stringField(stream, "protocol_name"), stringField(fmt, "format_name"),
                                            stringField(codec, "codec_name"),
                                            int(intValue(field(codec, "current_qn"), 0)),
                                            int(intValue(field(media, "width"), 0)),
                                            int(intValue(field(media, "height"), 0)), index > 0 });
                    }
                    ++index;
                }
            }
    return out;
}
std::vector<int> acceptedQualities(const Json& info)
{
    std::set<int> values;
    for (const auto& s : streams(info))
        for (const auto& f : field(s, "format"))
            for (const auto& c : field(f, "codec"))
                for (const auto& q : field(c, "accept_qn"))
                {
                    const auto n = intValue(q, 0);
                    if (n > 0 && n <= 30000)
                        values.insert(int(n));
                }
    return { values.begin(), values.end() };
}
std::tuple<int, int, int, int, int> candidateRank(const BiliCandidate& c)
{
    const int protocol = priority(c.protocol, { "http_stream", "http_hls", "http_dash" });
    const int format = c.protocol == "http_stream" ? priority(c.format, { "flv" }) :
                       c.protocol == "http_hls"    ? priority(c.format, { "fmp4", "ts" }) :
                                                     0;
    return { protocol, format, isP2pCdn(c.url) ? 0 : 1, c.qn, priority(c.codec, { "avc", "hevc", "av1" }) };
}
std::optional<BiliCandidate> selectCandidate(const std::vector<BiliCandidate>& candidates,
                                             const std::map<std::string, double>& latency)
{
    if (candidates.empty())
        return {};
    auto key = [&](const BiliCandidate& c) {
        auto it = latency.find(c.url);
        const auto value =
            it != latency.end() && std::isfinite(it->second) ? -it->second : -std::numeric_limits<double>::infinity();
        return std::make_tuple(value, candidateRank(c));
    };
    return *std::max_element(candidates.begin(), candidates.end(),
                             [&](const auto& a, const auto& b) { return key(a) < key(b); });
}
HttpResponse LiveResolver::get(const std::string& url, Headers query, Headers headers, int timeout)
{
    HttpRequest req{ "GET", url, {}, std::move(headers), std::move(query) };
    req.timeoutMs = timeout;
    req.cancelled = stop_;
    return http_.send(req);
}
std::map<std::string, double> LiveResolver::probeNodes(const std::vector<BiliCandidate>& candidates)
{
    const auto best = selectCandidate(candidates);
    if (!best)
        return {};
    std::vector<BiliCandidate> group;
    std::set<std::string> hosts;
    for (const auto& c : candidates)
        if (candidateRank(c) == candidateRank(*best) && hosts.insert(cdnHost(c.url)).second)
            group.push_back(c);
    if (group.size() < 2)
        return {};
    if (group.size() > 6)
        group.resize(6);
    std::vector<std::future<std::pair<std::string, double>>> futures;
    for (const auto& c : group)
        futures.push_back(std::async(std::launch::async, [&, c] {
            std::vector<double> samples;
            for (int i = 0; i < 2 && !(stop_ && *stop_); ++i)
            {
                HttpRequest request{
                    "GET",
                    c.url,
                    {},
                    { { "User-Agent", userAgent }, { "Referer", "https://live.bilibili.com/" }, { "Accept", "*/*" } }
                };
                request.timeoutMs = 2500;
                request.firstPayloadOnly = true;
                request.cancelled = stop_;
                const auto start = std::chrono::steady_clock::now();
                const auto response = http_.send(request);
                if (response.ok() && !response.body.empty())
                    samples.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
            }
            std::sort(samples.begin(), samples.end());
            return std::make_pair(c.url, samples.empty() ? std::numeric_limits<double>::infinity() :
                                                           samples[samples.size() / 2]);
        }));
    std::map<std::string, double> result;
    for (auto& f : futures)
    {
        const auto [url, time] = f.get();
        if (std::isfinite(time))
            result[url] = time;
    }
    return result;
}
BiliInspection LiveResolver::inspectBili(const std::string& input, int quality)
{
    const auto room = normalizeBiliRoom(input);
    if (!numericRoom(room))
        return { LiveStreamStatus::Absent };
    const auto data =
        get("https://api.live.bilibili.com/room/v1/Room/room_init", { { "id", room } }, biliHeaders(room)).json();
    const int code = intValue(field(data, "code"));
    if (code == 60004)
        return { LiveStreamStatus::Absent };
    if (code != 0)
        return {};
    const auto& payload = field(data, "data");
    if (!payload.is_object())
        return {};
    if (intValue(field(payload, "live_status"), 0) != 1)
        return { LiveStreamStatus::NotLive };
    const auto real = stringField(payload, "room_id", room);
    auto headers = biliHeaders(real);
    const auto cookie = biliCookie();
    if (!cookie.empty())
        headers["Cookie"] = cookie;
    auto play = [&](int qn) {
        return get("https://api.live.bilibili.com/xlive/web-room/v2/index/getRoomPlayInfo",
                   { { "room_id", real },
                     { "qn", std::to_string(qn) },
                     { "codec", "0,1,2" },
                     { "format", "0,1,2" },
                     { "mask", "0" },
                     { "no_playurl", "0" },
                     { "platform", "web" },
                     { "protocol", "0,1" },
                     { "eotf", "0,1,2" },
                     { "only_audio", "0" },
                     { "only_video", "0" },
                     { "ptype", "8" } },
                   headers)
            .json();
    };
    const int requested = quality > 0 ? quality : 30000;
    auto info = play(requested);
    auto candidates = intValue(field(info, "code")) == 0 ? collectCandidates(info) : std::vector<BiliCandidate>{};
    if (candidates.empty() && headers.erase("Cookie"))
    {
        info = play(requested);
        candidates = intValue(field(info, "code")) == 0 ? collectCandidates(info) : std::vector<BiliCandidate>{};
    }
    const auto ladder = acceptedQualities(info);
    if (quality <= 0 && !ladder.empty() &&
        std::none_of(candidates.begin(), candidates.end(), [&](const auto& c) { return c.qn == ladder.back(); }))
    {
        const auto pinned = play(ladder.back());
        auto extra = intValue(field(pinned, "code")) == 0 ? collectCandidates(pinned) : std::vector<BiliCandidate>{};
        if (!extra.empty())
            candidates = std::move(extra);
    }
    return { candidates.empty() ? LiveStreamStatus::Error : LiveStreamStatus::Normal, real, ladder,
             std::move(candidates) };
}
LiveStreamInfo LiveResolver::bilibili(const std::string& input, bool probe)
{
    const auto inspection = inspectBili(input);
    if (inspection.status != LiveStreamStatus::Normal)
        return { inspection.status };
    const auto& candidates = inspection.candidates;
    auto env = qEnvironmentVariable("MHY_SCANNER_CDN_PROBE").trimmed().toLower();
    if (QStringList{ "0", "false", "no", "off" }.contains(env))
        probe = false;
    if (QStringList{ "1", "true", "yes", "on" }.contains(env))
        probe = true;
    const auto latency = probe ? probeNodes(candidates) : std::map<std::string, double>{};
    const auto chosen = selectCandidate(candidates, latency);
    if (!chosen)
        return {};
    const auto kind = chosen->protocol + "/" + chosen->format + "/" + chosen->codec;
    const auto found = latency.find(chosen->url);
    const double ms = found == latency.end() ? -1 : found->second * 1000;
    writeLog("bili stream: " + kind + " qn=" + std::to_string(chosen->qn) + " host=" + cdnHost(chosen->url) +
             " first_payload_ms=" + std::to_string(ms));
    return { LiveStreamStatus::Normal,
             chosen->url,
             { { "user_agent", userAgent },
               { "headers", "Referer: https://live.bilibili.com/\r\nOrigin: https://live.bilibili.com\r\n" } },
             chosen->qn,
             kind,
             ms };
}
std::string LiveResolver::douyinCookie()
{
    auto env = qEnvironmentVariable("MHY_SCANNER_DOUYIN_COOKIE").trimmed().toStdString();
    if (!env.empty())
        return safeCookie(env) ? env : "";
    static std::mutex mutex;
    static std::string cache;
    static long long refreshed = 0;
    const std::lock_guard lock(mutex);
    if (cache.empty() || QDateTime::currentSecsSinceEpoch() - refreshed > 3600)
    {
        const auto response = get("https://live.douyin.com/", {}, { { "User-Agent", userAgent } });
        if (response.ok())
        {
            cache = response.cookies;
            refreshed = QDateTime::currentSecsSinceEpoch();
        }
    }
    return cache;
}
std::string douyinStreamLink(const Json& room)
{
    const auto& stream = field(room, "stream_url");
    auto unpack = [](const Json& value) {
        return stringField(field(field(field(parseJson(textValue(value)), "data"), "origin"), "main"), "flv");
    };
    for (const auto& item : field(stream, "pull_datas"))
    {
        auto link = unpack(field(item, "stream_data"));
        if (!link.empty())
            return link;
    }
    auto link = unpack(field(field(field(stream, "live_core_sdk_data"), "pull_data"), "stream_data"));
    if (!link.empty())
        return link;
    // Older rooms expose flv_pull_url directly.
    const auto& direct = field(stream, "flv_pull_url");
    for (const auto key : { "ORIGIN", "FULL_HD1", "HD1", "SD1" })
        if (!stringField(direct, key).empty())
            return stringField(direct, key);
    return {};
}
LiveStreamInfo LiveResolver::douyin(const std::string& input)
{
    auto room = QString::fromStdString(input).trimmed().toStdString();
    const auto match = QRegularExpression("live\\.douyin\\.com/(\\d+)").match(QString::fromStdString(room));
    if (match.hasMatch())
        room = match.captured(1).toStdString();
    if (!numericRoom(room))
        return { LiveStreamStatus::Absent };
    const auto cookie = douyinCookie();
    const auto info =
        get("https://live.douyin.com/webcast/room/web/enter/",
            { { "aid", "6383" },
              { "app_name", "douyin_web" },
              { "live_id", "1" },
              { "device_platform", "web" },
              { "browser_language", "zh-CN" },
              { "browser_platform", "Win32" },
              { "browser_name", "Edge" },
              { "browser_version", "139.0.0.0" },
              { "is_need_double_stream", "false" },
              { "web_rid", room } },
            { { "User-Agent", userAgent }, { "Referer", "https://live.douyin.com/" }, { "Cookie", cookie } })
            .json();
    if (!info.is_object())
        return {};
    if (intValue(field(info, "status_code")) != 0)
        return { LiveStreamStatus::Absent };
    const auto& rooms = field(field(info, "data"), "data");
    if (!rooms.is_array() || rooms.empty())
        return {};
    const auto status = intValue(field(rooms[0], "status"));
    if (status == 4)
        return { LiveStreamStatus::NotLive };
    if (status != 2)
        return {};
    const auto link = douyinStreamLink(rooms[0]);
    if (link.empty())
        return {};
    Headers options = { { "user_agent", userAgent },
                        { "headers", "Referer: https://live.douyin.com/\r\n" +
                                         (cookie.empty() ? "" : "Cookie: " + cookie + "\r\n") } };
    return { LiveStreamStatus::Normal, link, options, 0, "http_stream/flv" };
}
LiveStreamInfo LiveResolver::resolve(LivePlatform platform, const std::string& room, bool probe)
{
    try
    {
        return platform == LivePlatform::BiliBili ? bilibili(room, probe) : douyin(room);
    }
    catch (const std::exception&)
    {
        writeLog("live resolver: malformed response");
        return {};
    }
}
