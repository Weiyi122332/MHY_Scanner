#include "ConfigDate.h"
#include "CryptoKit.h"
#include "MhyApi.hpp"
#include "Monitor.h"
#include "Paths.h"
#include "ScannerBase.hpp"
#include "StreamRetry.hpp"
#include "LiveDiagnostics.h"
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QDateTime>
#include <QImage>
#include <deque>
#include <iostream>
#include <stdexcept>
#include <functional>
#define CHECK(x)                                                                                         \
    do                                                                                                   \
    {                                                                                                    \
        if (!(x))                                                                                        \
            throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " + #x); \
    } while (false)
class FakeHttp : public HttpTransport
{
public:
    std::vector<HttpRequest> calls;
    std::deque<HttpResponse> responses;
    void push(const Json& data, int status = 200, Headers headers = {})
    {
        responses.push_back({ status, data.dump(), headers, {}, {} });
    }
    HttpResponse send(const HttpRequest& input) override
    {
        calls.push_back(input);
        if (responses.empty())
            return {};
        auto result = responses.front();
        responses.pop_front();
        return result;
    }
};
Json playFixture(int qn = 400, std::vector<int> ladder = { 400, 10000 })
{
    return {
        { "code", 0 },
        { "data",
          { { "playurl_info",
              { { "playurl",
                  { { "stream",
                      Json::array(
                          { { { "protocol_name", "http_stream" },
                              { "format",
                                Json::array(
                                    { { { "format_name", "flv" },
                                        { "codec",
                                          Json::array(
                                              { { { "codec_name", "avc" },
                                                  { "current_qn", qn },
                                                  { "accept_qn", ladder },
                                                  { "base_url", "/live.flv" },
                                                  { "url_info",
                                                    Json::array(
                                                        { { { "host", "https://direct.example" }, { "extra", "?x=1" } },
                                                          { { "host", "https://fast.example" },
                                                            { "extra",
                                                              "?x=2" } } }) } } }) } } }) } } }) } } } } } } }
    };
}
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QTemporaryDir temp(QDir::currentPath() + "/native-tests-XXXXXX");
    CHECK(temp.isValid());
    qputenv("MHY_SCANNER_HOME", temp.path().toUtf8());
    int passed = 0, failed = 0;
    auto run = [&](const char* name, std::function<void()> f) {
        try
        {
            f();
            ++passed;
            std::cout << "PASS " << name << "\n";
        }
        catch (const std::exception& e)
        {
            ++failed;
            std::cerr << "FAIL " << name << ": " << e.what() << "\n";
        }
    };
    run("crypto vectors", [] {
        CHECK(Md5("abc") == "900150983cd24fb0d6963f7d28e17f72");
        CHECK(HmacSha256("The quick brown fox jumps over the lazy dog", "key") ==
              "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8");
        CHECK(QByteArray::fromBase64(QByteArray::fromStdString(MhyApi::encrypt("13800138000"))).size() == 128);
        CHECK(rsaEncrypt("password", "invalid").empty());
        auto ds = MhyApi::dataSign("{}", "x=1");
        auto parts = QString::fromStdString(ds).split(',');
        CHECK(parts.size() == 3);
        CHECK(parts[1].toInt() >= 100001 && parts[1].toInt() <= 200000);
        CHECK(parts[2].toStdString() == Md5("salt=" + std::string(mihoyobbs_salt_x6) + "&t=" + parts[0].toStdString() +
                                            "&r=" + parts[1].toStdString() + "&b={}&q=x=1"));
    });
    run("URL and cookie parsing", [] {
        CHECK(urlParam("https://x/?ticket=a%2Bb&app_id=4", "ticket") == "a+b");
        CHECK(urlParam("https://x/?tk=t#/token_types=1", "token_types") == "1");
        CHECK(urlParam("https://x/?not_ticket=x", "ticket").empty());
        auto cookies = parseCookies(" stoken=v2_abc==; mid=M ; stoken=second");
        CHECK(cookies["stoken"] == "v2_abc==");
        CHECK(cookies["mid"] == "M");
        CHECK(validUid("123"));
        CHECK(!validUid(""));
        CHECK(!validUid("１２３"));
        CHECK(!safeCookie("x\r\nCookie:bad"));
    });
    run("game routing", [] {
        for (const auto& [biz, id] : std::initializer_list<std::pair<const char*, int>>{
                 { "bh3_cn", 1 }, { "hk4e_cn", 4 }, { "hkrpg_cn", 8 }, { "nap_cn", 12 } })
        {
            auto a = parseGameQr(std::string("https://x/?ticket=T&biz_key=") + biz);
            CHECK(a);
            CHECK(int(a->game) == id);
            CHECK(a->scanUrl.find(biz) != std::string::npos);
            auto b = parseGameQr("https://x/?tk=T&app_id=" + std::to_string(id));
            CHECK(b);
            CHECK(b->confirmUrl.ends_with("/confirm"));
        }
        CHECK(!parseGameQr("https://x/?ticket=T&app_id=999"));
        CHECK(!parseGameQr("https://x/?app_id=4"));
    });
    run("config migration and atomic persistence", [&] {
        const auto path = temp.path() + "/partial.json";
        QFile file(path);
        CHECK(file.open(QIODevice::WriteOnly));
        file.write("\xEF\xBB\xBF{\"account\":[{\"uid\":123,\"type\":\"official\"}],\"num\":1,\"last_account\":1,"
                   "\"custom\":42}");
        file.close();
        ConfigDate c(path);
        CHECK(c.snapshot()["live_cdn_probe"] == true);
        CHECK(c.snapshot()["account"][0]["uid"] == "123");
        CHECK(c.snapshot()["custom"] == 42);
        c.update([](Json& d) { d["account"][0]["note"] = "中文备注"; });
        CHECK(ConfigDate(path).snapshot()["account"][0]["note"] == "中文备注");
        CHECK(c.addAccount({ { "uid", "456" }, { "type", "官服" } }) == 1);
        CHECK(c.addAccount({ { "uid", "456" }, { "type", "官服" } }) == -1);
        c.update([](Json& d) { d["last_account"] = 2; });
        CHECK(c.deleteAccount(0));
        CHECK(c.snapshot()["last_account"] == 1);
        CHECK(c.deleteAccount(0));
        CHECK(c.snapshot()["last_account"] == 0);
        CHECK(!c.deleteAccount(9));
        for (int i = 0; i < 7; ++i)
            c.rememberRoom(std::to_string(i));
        c.rememberRoom(" 3 ");
        CHECK(c.snapshot()["live_room_ids"].size() == 5);
        CHECK(c.snapshot()["live_room_ids"][0] == "3");
        c.rememberRoom("");
        CHECK(c.snapshot()["live_room_id"] == "3");
    });
    run("corrupt config is preserved", [&] {
        const auto path = temp.path() + "/broken.json";
        QFile f(path);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("{bad");
        f.close();
        bool threw = false;
        try
        {
            ConfigDate c(path);
        }
        catch (...)
        {
            threw = true;
        }
        CHECK(threw);
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(f.readAll() == "{bad");
    });
    run("passport account QR state and tokens", [] {
        FakeHttp h;
        MhyApi api(h);
        h.push({ { "retcode", 0 }, { "data", { { "url", "https://x/?tk=T" }, { "ticket", "T" } } } });
        CHECK(api.createQr().ticket == "T");
        CHECK(h.calls.back().url.ends_with("/createQRLogin"));
        CHECK(h.calls.back().headers["x-rpc-app_id"] == "dw9y09jqjpxc");
        for (const auto& [text, state] : std::initializer_list<std::pair<const char*, LoginQRCodeState>>{
                 { "Created", LoginQRCodeState::Init },
                 { "Scanned", LoginQRCodeState::Scanned },
                 { "invalid", LoginQRCodeState::Expired } })
        {
            h.push({ { "retcode", 0 }, { "data", { { "status", text } } } });
            CHECK(api.queryQr("T").state == state);
        }
        h.push({ { "retcode", 0 },
                 { "data",
                   { { "status", "Confirmed" },
                     { "tokens", Json::array({ { { "token", "v2_token" } } }) },
                     { "user_info", { { "aid", "123" }, { "mid", "M" } } } } } });
        auto result = api.queryQr("T");
        CHECK(result.state == LoginQRCodeState::Confirmed);
        CHECK(result.tokens.token == "v2_token");
        h.push({ { "retcode", 0 }, { "data", { { "status", "Confirmed" }, { "tokens", Json::array() } } } });
        CHECK(api.queryQr("T").state == LoginQRCodeState::Expired);
        h.push({ { "retcode", 0 } }, 500);
        CHECK(api.createQr().code == -1);
    });
    run("stoken validation and three exchange paths", [] {
        FakeHttp h;
        MhyApi api(h);
        h.push({ { "retcode", 0 } });
        CHECK(api.checkStoken("v2_T", "M"));
        CHECK(h.calls.back().headers["Cookie"] == "stoken=v2_T;mid=M");
        h.push({ { "retcode", -100 } });
        h.push({ { "retcode", 0 }, { "data", { { "game_token", "G" } } } });
        CHECK(api.gameTokenByStoken("v2_T", "M").second == "G");
        CHECK(h.calls[h.calls.size() - 2].headers["Cookie"] == "stoken_v2=v2_T; mid=M");
        CHECK(h.calls.back().headers["Cookie"] == "stoken=v2_T; mid=M");
        h.push({ { "retcode", -100 } });
        h.push({ { "retcode", -100 } });
        h.push({ { "retcode", 0 }, { "data", { { "game_token", "Q" } } } });
        CHECK(api.gameTokenByStoken("v2_T", "M").second == "Q");
        CHECK(h.calls.back().query["stoken"] == "v2_T");
        auto before = h.calls.size();
        CHECK(std::get<0>(api.stokenByGameToken("invalid", "G")) == -1);
        CHECK(h.calls.size() == before);
        h.push({ { "retcode", 0 },
                 { "data", { { "token", { { "token", "T" } } }, { "user_info", { { "mid", "M" } } } } } });
        CHECK(std::get<1>(api.stokenByGameToken("123", "G")) == "M");
        CHECK(parseJson(h.calls.back().body)["account_id"] == 123);
    });
    run("official two phase game login", [] {
        FakeHttp h;
        MhyApi api(h);
        h.push({ { "retcode", 0 }, { "data", { { "passport_qr_url", "https://x/?tk=T#/token_types=1" } } } });
        const auto qr =
            api.pandaScan("https://api-sdk.mihoyo.com/hk4e_cn/combo/panda/qrcode/scan", "T", GameType::Genshin);
        auto body = parseJson(h.calls.back().body);
        CHECK(body["passport_app_id"] == "bll8iq97cem8");
        CHECK(body["app_id"] == 4);
        h.push({ { "retcode", 0 } });
        CHECK(api.passportLogin(qr, "v2_T", "M", false));
        CHECK(h.calls.back().url.ends_with("/scanQRLogin"));
        CHECK(parseJson(h.calls.back().body)["token_types"] == Json::array({ "1" }));
        h.push({ { "retcode", 0 } });
        CHECK(api.passportLogin(qr, "v2_T", "M", true));
        CHECK(h.calls.back().url.ends_with("/confirmQRLogin"));
        auto before = h.calls.size();
        CHECK(!api.passportLogin("https://x/", "T", "M", false));
        CHECK(h.calls.size() == before);
    });
    run("SMS signature captcha and action type", [] {
        FakeHttp h;
        MhyApi api(h);
        Json aigis = { { "session_id", "S" },
                       { "mmt_type", 1 },
                       { "data", Json{ { "gt", "GT" }, { "challenge", "CH" } }.dump() } };
        h.push({ { "retcode", -3101 } }, 200, { { "x-rpc-aigis", aigis.dump() } });
        auto [code, c] = api.createCaptcha("13800138000");
        CHECK(code == -3101);
        CHECK(c.gt == "GT");
        CHECK(c.session_id == "S");
        CHECK(h.calls.back().body.find("13800138000") == std::string::npos);
        CHECK(h.calls.back().headers.contains("DS"));
        h.push({ { "retcode", 0 }, { "data", { { "action_type", "login" } } } });
        auto sent = api.createCaptcha("13800138000", "S;proof");
        CHECK(sent.second.action_type == "login");
        CHECK(h.calls.back().headers["X-Rpc-Aigis"] == "S;proof");
        h.push({ { "retcode", 0 },
                 { "data",
                   { { "token", { { "token", "v2_T" } } }, { "user_info", { { "aid", "123" }, { "mid", "M" } } } } } });
        auto r = api.mobileLogin("login", "13800138000", "123456");
        CHECK(r.code == 0);
        CHECK(r.tokens.aid == "123");
        CHECK(parseJson(h.calls.back().body)["action_type"] == "login");
    });
    run("BH3 signatures and SDK failure", [] {
        Json value = { { "device", "d" }, { "app_id", 1 } };
        CHECK(MhyApi::comboSign(value) == HmacSha256("device=d&app_id=1", "0ebc517adb1b62c6b408df153331f9aa"));
        value["sign"] = "ignored";
        CHECK(MhyApi::comboSign(value) == HmacSha256("device=d&app_id=1", "0ebc517adb1b62c6b408df153331f9aa"));
        CHECK(MhyApi::biliSign({ { "pwd", "a+b/c=d" }, { "uid", "1" } }).find("pwd=a%2Bb%2Fc%3Dd") !=
              std::string::npos);
        FakeHttp h;
        MhyApi api(h);
        h.push({ { "code", 0 }, { "uname", "captain" } });
        CHECK(api.biliUser("1", "ak").name == "captain");
        h.push({ { "rsa_key", "invalid" }, { "hash", "h" } });
        CHECK(api.biliPassword("user", "password").code == -1);
        h.push({ { "retcode", 0 }, { "data", { { "open_id", "O" }, { "combo_token", "C" }, { "combo_id", "I" } } } });
        CHECK(std::get<0>(api.bh3Login("1", "ak")) == 0);
        CHECK(parseJson(parseJson(h.calls.back().body)["data"].get<std::string>())["uid"] == "1");
    });
    run("account type and UID checks", [] {
        FakeHttp h;
        MhyApi api(h);
        CHECK(api.checkAccount({ { "uid", "bad" }, { "type", "官服" } }).status == "UID异常");
        CHECK(h.calls.empty());
        h.push({ { "retcode", 0 } });
        CHECK(api.checkAccount({ { "uid", "123" }, { "type", "官服" }, { "access_key", "T" }, { "mid", "M" } }).valid);
        CHECK(api.checkAccount({ { "uid", "1" }, { "type", "other" } }).status == "未知类型");
    });
    run("Bili candidates protocol quality CDN rank", [] {
        auto candidates = collectCandidates(playFixture());
        CHECK(candidates.size() == 2);
        CHECK(acceptedQualities(playFixture()).back() == 10000);
        candidates.push_back({ "https://hls.example/a", "http_hls", "fmp4", "hevc", 30000 });
        CHECK(selectCandidate(candidates)->format == "flv");
        candidates.push_back({ "https://302node.mcdn.bilivideo.com/a", "http_stream", "flv", "avc", 30000 });
        CHECK(!isP2pCdn(selectCandidate(candidates)->url));
        CHECK(isP2pCdn(candidates.back().url));
        CHECK(selectCandidate(candidates, { { candidates[1].url, 0.05 }, { candidates[0].url, 0.2 } })->url ==
              candidates[1].url);
        CHECK(collectCandidates(Json()).empty());
        CHECK(!selectCandidate({}));
        CHECK(normalizeBiliRoom(" https://live.bilibili.com/blanc/6?x=1 ") == "6");
        CHECK(normalizeBiliRoom("https://x/?room_id=42") == "42");
    });
    run("Bili highest quality negotiation and expired cookie fallback", [] {
        setBiliSession("SESSDATA=mock");
        FakeHttp h;
        LiveResolver resolver(h);
        h.push({ { "code", 0 }, { "data", { { "live_status", 1 }, { "room_id", 123 } } } });
        h.push({ { "code", -101 } });
        h.push(playFixture());
        h.push(playFixture(10000));
        auto result = resolver.resolve(LivePlatform::BiliBili, "6", false);
        CHECK(result.status == LiveStreamStatus::Normal);
        CHECK(result.qn == 10000);
        CHECK(h.calls.size() == 4);
        CHECK(h.calls[1].headers.contains("Cookie"));
        CHECK(!h.calls[2].headers.contains("Cookie"));
        CHECK(h.calls[3].query["qn"] == "10000");
        CHECK(result.options["headers"].find("Referer:") != std::string::npos);
        setBiliSession("");
        FakeHttp absent;
        absent.push({ { "code", 60004 } });
        CHECK(LiveResolver(absent).resolve(LivePlatform::BiliBili, "6", false).status == LiveStreamStatus::Absent);
    });
    run("Douyin payload variants", [] {
        const auto encoded = Json{
            { "data", { { "origin", { { "main", { { "flv", "https://stream.example/live.flv" } } } } } } }
        }.dump();
        CHECK(douyinStreamLink(
                  { { "stream_url", { { "pull_datas", { { "first", { { "stream_data", encoded } } } } } } } }) ==
              "https://stream.example/live.flv");
        CHECK(douyinStreamLink(
                  { { "stream_url",
                      { { "live_core_sdk_data", { { "pull_data", { { "stream_data", encoded } } } } } } } }) ==
              "https://stream.example/live.flv");
        CHECK(douyinStreamLink({ { "stream_url", { { "pull_datas", { { "x", { { "stream_data", "bad" } } } } } } } })
                  .empty());
    });
    run("Bili explicit quality candidate inspection", [] {
        FakeHttp h;
        h.push({ { "code", 0 }, { "data", { { "live_status", 1 }, { "room_id", 123 } } } });
        h.push(playFixture(150, { 150, 400, 10000 }));
        const auto result = LiveResolver(h).inspectBili("6", 150);
        CHECK(result.status == LiveStreamStatus::Normal);
        CHECK(result.room == "123");
        CHECK(result.candidates.size() == 2);
        CHECK(result.qualities == std::vector<int>({ 150, 400, 10000 }));
        CHECK(h.calls.size() == 2);
        CHECK(h.calls[1].query["qn"] == "150");
    });
    run("latency correlation mirrored offset and static-frame rejection", [] {
        std::vector<TimedFrame> a, b;
        uint64_t seed = 8191;
        for (int i = 0; i < 120; ++i)
        {
            FrameHash hash;
            for (auto& value : hash)
            {
                seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
                value = seed;
            }
            a.push_back({ i * 0.1, 0, hash });
            b.push_back({ i * 0.1 + 1.2, 0, hash });
        }
        const auto ab = alignmentCurve(a, b), ba = alignmentCurve(b, a);
        CHECK(ab["ok"] == true);
        CHECK(ab["reliable"] == true);
        CHECK(ab["peak_shift_seconds"] == 1.2);
        CHECK(ba["peak_shift_seconds"] == -1.2);
        for (auto& frame : a)
            frame.hash = {};
        for (auto& frame : b)
            frame.hash = {};
        CHECK(alignmentCurve(a, b)["reliable"] == false);
        CHECK(alignmentCurve({}, b)["ok"] == false);
        cv::Mat small(16, 16, CV_8UC1, cv::Scalar(0));
        small.colRange(8, 16).setTo(255);
        cv::Mat big(32, 32, CV_8UC1, cv::Scalar(0));
        big.colRange(16, 32).setTo(255);
        CHECK(frameHash(small) == frameHash(big));
        CHECK(frameHash(small) != FrameHash{});
    });
    run("stream reconnect backoff and exhaustion", [] {
        bool stop = false;
        int consumes = 0, refreshes = 0;
        std::vector<int> delays;
        const auto code = monitorConnections([&] { return stop; },
                                             [&] {
                                                 ++consumes;
                                                 return ConnectionEnd::Ended;
                                             },
                                             [&] {
                                                 ++refreshes;
                                                 return LiveStreamStatus::Normal;
                                             },
                                             [&](int delay) {
                                                 delays.push_back(delay);
                                                 return true;
                                             });
        CHECK(code == ScanRet::LIVESTOP);
        CHECK(consumes == 11);
        CHECK(refreshes == 10);
        CHECK(delays == std::vector<int>({ 2, 4, 8, 16, 32, 60, 60, 60, 60, 60 }));
    });
    run("stream transient resolver errors recover", [] {
        int consumes = 0, refreshes = 0;
        const auto code = monitorConnections(
            [] { return false; }, [&] { return ++consumes == 2 ? ConnectionEnd::Stopped : ConnectionEnd::Ended; },
            [&] { return ++refreshes == 1 ? LiveStreamStatus::Error : LiveStreamStatus::Normal; },
            [](int) { return true; });
        CHECK(code == ScanRet::UNKNOW);
        CHECK(refreshes == 2);
        CHECK(consumes == 2);
    });
    run("stream user stop offline and fatal outcomes", [] {
        bool stop = true;
        int calls = 0;
        CHECK(monitorConnections([&] { return stop; },
                                 [&] {
                                     ++calls;
                                     return ConnectionEnd::Ended;
                                 },
                                 [] { return LiveStreamStatus::Normal; }, [](int) { return true; }) == ScanRet::UNKNOW);
        CHECK(calls == 0);
        stop = false;
        CHECK(monitorConnections([&] { return stop; }, [] { return ConnectionEnd::Ended; },
                                 [] { return LiveStreamStatus::NotLive; },
                                 [](int) { return true; }) == ScanRet::LIVESTOP);
        CHECK(monitorConnections([] { return false; }, [] { return ConnectionEnd::Fatal; },
                                 [] { return LiveStreamStatus::Normal; },
                                 [](int) { return true; }) == ScanRet::STREAMERROR);
        CHECK(monitorConnections([] { return false; }, [] { return ConnectionEnd::Ended; },
                                 [] {
                                     throw std::runtime_error("must not resolve");
                                     return LiveStreamStatus::Normal;
                                 },
                                 [](int) { return false; }) == ScanRet::UNKNOW);
        CHECK(Monitor::urlExpiry("https://x/a?expires=123") == 123);
        CHECK(Monitor::urlExpiry("https://x/a?expires=invalid") == 0);
    });
    run("DPAPI session compatibility", [] {
        CHECK(saveBiliSession("mock_session", QDateTime::currentSecsSinceEpoch() + 60));
        setBiliSession("");
        restoreBiliSession();
        CHECK(biliCookie() == "SESSDATA=mock_session");
        clearBiliSession();
        CHECK(biliCookie().empty());
        setBiliSession("SESSDATA=expired", 1);
        CHECK(biliCookie().empty());
        CHECK(!saveBiliSession("bad\r\n", 0));
    });
    run("four game QR fixtures and QR generation", [] {
        QRScanner scanner(QString(TEST_DATA_DIR) + "/../../ScanModel");
        CHECK(scanner.backend() == "wechat_qrcode");
        for (const auto name : { "bh3_cn", "hk4e_cn", "hkrpg_cn", "nap_cn" })
        {
            auto image = readImage(QString(TEST_DATA_DIR) + "/qr/" + name + ".png");
            CHECK(!image.empty());
            const auto payloads = scanner.decode(image);
            CHECK(!payloads.empty());
            CHECK(parseGameQr(payloads[0]).has_value());
        }
        auto image = encodeQrImage("https://x/?ticket=TEST&app_id=4", 600).convertToFormat(QImage::Format_Grayscale8);
        cv::Mat view(image.height(), image.width(), CV_8UC1, image.bits(), image.bytesPerLine());
        auto values = scanner.decode(view);
        CHECK(!values.empty());
        CHECK(urlParam(values[0], "ticket") == "TEST");
        QRScanner fallback("nonexistent");
        CHECK(fallback.backend() == "qrcode_detector");
        CHECK(!fallback.decode(view).empty());
    });
    std::cout << passed << " groups passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
