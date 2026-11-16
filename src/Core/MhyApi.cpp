#include "MhyApi.hpp"
#include "BiliParams.hpp"
#include "CryptoKit.h"
#include "Paths.h"
#include <QDateTime>
#include <QRandomGenerator>
#include <QUuid>
#include <QUrl>
#include <mutex>
namespace
{
const std::string passport = "https://passport-api.mihoyo.com/account/ma-cn-passport/app/";
const std::string takumi = "https://api-takumi.mihoyo.com";
const std::string bili = "https://line1-sdk-center-login-sh.biligame.net/api/client/";
constexpr const char* appId = "bll8iq97cem8";
constexpr const char* bh3Device = "0000000000000000";
long long now()
{
    return QDateTime::currentSecsSinceEpoch();
}
Headers passportHeaders(bool account = false)
{
    return { { "Content-Type", "application/json" },
             { "x-rpc-app_id", account ? "dw9y09jqjpxc" : appId },
             { "x-rpc-device_id", MhyApi::deviceId() } };
}
Headers biliHeaders()
{
    return { { "User-Agent", "Mozilla/5.0 BSGameSDK" },
             { "Content-Type", "application/x-www-form-urlencoded" },
             { "Host", "line1-sdk-center-login-sh.biligame.net" } };
}
PassportTokens tokens(const Json& data, bool plural = false)
{
    const auto& list = field(data, "tokens");
    const auto& token = plural ? (list.is_array() && !list.empty() ? list[0] : Json()) : field(data, "token");
    return { stringField(token, "token"), stringField(field(data, "user_info"), "mid"),
             stringField(field(data, "user_info"), "aid") };
}
int retcode(const Json& value, const char* key = "retcode")
{
    return int(intValue(field(value, key)));
}
}
std::string MhyApi::deviceId()
{
    static const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    return id;
}
Headers MhyApi::requestHeaders()
{
    return { { "User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) miHoYoBBS/2.76.1" },
             { "Accept", "application/json" },
             { "x-rpc-app_id", appId },
             { "x-rpc-app_version", "2.76.1" },
             { "x-rpc-client_type", "2" },
             { "x-rpc-device_id", deviceId() },
             { "x-rpc-device_name", "" },
             { "x-rpc-game_biz", "bbs_cn" },
             { "x-rpc-sdk_version", "2.16.0" } };
}
std::string MhyApi::dataSign(const std::string& body, const std::string& query)
{
    const auto t = std::to_string(now()), r = std::to_string(QRandomGenerator::global()->bounded(100001, 200001));
    return t + "," + r + "," +
           Md5("salt=" + std::string(mihoyobbs_salt_x6) + "&t=" + t + "&r=" + r + "&b=" + body + "&q=" + query);
}
std::string MhyApi::encrypt(const std::string& text)
{
    static const std::string key = "-----BEGIN PUBLIC KEY-----\n"
                                   "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQDDvekdPMHN3AYhm/vktJT+YJr7"
                                   "cI5DcsNKqdsx5DZX0gDuWFuIjzdwButrIYPNmRJ1G8ybDIF7oDW2eEpm5sMbL9zs"
                                   "9ExXCdvqrn51qELbqj0XxtMTIpaCHFSI50PfPpTFV9Xt/hmyVwokoOXFlAEgCn+Q"
                                   "CgGs52bFoYMtyi+xEQIDAQAB\n-----END PUBLIC KEY-----";
    return rsaEncrypt(text, key);
}
HttpResponse MhyApi::request(std::string method, std::string url, std::string body, Headers headers, Headers query)
{
    HttpRequest req{ std::move(method), std::move(url), std::move(body), std::move(headers), std::move(query) };
    req.cancelled = cancelled_;
    auto response = http_.send(req);
    if (!response.ok())
        writeLog("API request failed: " + QUrl(QString::fromStdString(req.url)).path().toStdString() +
                 " http=" + std::to_string(response.status));
    return response;
}
Json MhyApi::post(const std::string& url, const Json& body, Headers headers)
{
    return request("POST", url, body.dump(), std::move(headers)).json();
}
QrLogin MhyApi::createQr()
{
    const auto data = post(passport + "createQRLogin", Json::object(), passportHeaders(true));
    if (retcode(data) != 0)
        return {};
    const auto& payload = field(data, "data");
    QrLogin result{ 0, stringField(payload, "url"), stringField(payload, "ticket") };
    if (result.url.empty() || result.ticket.empty())
        return {};
    return result;
}
QrState MhyApi::queryQr(const std::string& ticket)
{
    const auto data = post(passport + "queryQRLoginStatus", { { "ticket", ticket } }, passportHeaders(true));
    if (retcode(data) != 0)
        return {};
    const auto& payload = field(data, "data");
    const auto state = stringField(payload, "status");
    if (state == "Created")
        return { LoginQRCodeState::Init, {} };
    if (state == "Scanned")
        return { LoginQRCodeState::Scanned, {} };
    if (state == "Confirmed")
    {
        auto t = tokens(payload, true);
        if (t.valid())
            return { LoginQRCodeState::Confirmed, t };
    }
    return {};
}
std::string MhyApi::userName(const std::string& uid)
{
    const auto data =
        request("GET", "https://bbs-api.miyoushe.com/user/api/getUserFullInfo", {}, {}, { { "uid", uid } }).json();
    return stringField(field(field(data, "data"), "user_info"), "nickname");
}
std::tuple<int, std::string, std::string> MhyApi::stokenByGameToken(const std::string& uid, const std::string& token)
{
    if (!validUid(uid))
        return { -1, {}, {} };
    unsigned long long id = 0;
    try
    {
        id = std::stoull(uid);
    }
    catch (...)
    {
        return { -1, {}, {} };
    }
    const auto data = post(takumi + "/account/ma-cn-session/app/getTokenByGameToken",
                           { { "account_id", id }, { "game_token", token } }, requestHeaders());
    const int code = retcode(data);
    if (code != 0)
        return { code, {}, {} };
    const auto t = tokens(field(data, "data"));
    if (t.token.empty() || t.mid.empty())
        return { -1, {}, {} };
    return { 0, t.mid, t.token };
}
std::pair<int, std::string> MhyApi::gameTokenByStoken(const std::string& stoken, const std::string& mid)
{
    auto parse = [](const HttpResponse& r) -> std::pair<int, std::string> {
        const auto data = r.json();
        const int code = retcode(data);
        const auto token = stringField(field(data, "data"), "game_token");
        return { code == 0 && token.empty() ? -1 : code, token };
    };
    std::pair<int, std::string> result{ -1, {} };
    if (stoken.starts_with("v2_"))
    {
        result = parse(request("GET", takumi + "/auth/api/getGameToken", {},
                               { { "Cookie", "stoken_v2=" + stoken + "; mid=" + mid } }));
        if (result.first == 0)
            return result;
    }
    result = parse(
        request("GET", takumi + "/auth/api/getGameToken", {}, { { "Cookie", "stoken=" + stoken + "; mid=" + mid } }));
    if (result.first == 0)
        return result;
    const auto fallback =
        parse(request("GET", takumi + "/auth/api/getGameToken", {}, {}, { { "stoken", stoken }, { "mid", mid } }));
    return fallback.first == 0 || result.first == -1 ? fallback : result;
}
bool MhyApi::checkStoken(const std::string& stoken, const std::string& mid)
{
    if (stoken.empty() || mid.empty() || !safeCookie(stoken + mid))
        return false;
    return retcode(request("GET", takumi + "/auth/api/getCookieAccountInfoBySToken", {},
                           { { "Accept", "application/json" }, { "Cookie", "stoken=" + stoken + ";mid=" + mid } })
                       .json()) == 0;
}
std::string MhyApi::pandaScan(const std::string& url, const std::string& ticket, GameType game)
{
    if (url.empty() || ticket.empty())
        return {};
    const auto data = post(url,
                           { { "passport_app_id", appId },
                             { "ticket", ticket },
                             { "app_id", int(game) },
                             { "device", deviceId() },
                             { "ts", now() } },
                           passportHeaders());
    writeLog("panda scan: app_id=" + std::to_string(int(game)) + " retcode=" + std::to_string(retcode(data)));
    return retcode(data) == 0 ? stringField(field(data, "data"), "passport_qr_url") : "";
}
bool MhyApi::passportLogin(const std::string& qr, const std::string& stoken, const std::string& mid, bool confirm)
{
    const auto ticket = urlParam(qr, "tk"), types = urlParam(qr, "token_types");
    if (ticket.empty() || types.empty() || !safeCookie(stoken + mid))
        return false;
    auto headers = passportHeaders();
    headers["Cookie"] = "stoken=" + stoken + ";mid=" + mid;
    const auto data = post(passport + (confirm ? "confirmQRLogin" : "scanQRLogin"),
                           { { "ticket", ticket }, { "token_types", Json::array({ types }) } }, headers);
    writeLog(std::string(confirm ? "passport confirm: " : "passport scan: ") +
             "retcode=" + std::to_string(retcode(data)));
    return retcode(data) == 0;
}
bool MhyApi::scanQr(const std::string& url, const std::string& ticket, GameType game)
{
    return retcode(post(url, { { "app_id", int(game) }, { "device", deviceId() }, { "ticket", ticket } })) == 0;
}
bool MhyApi::confirmQr(const std::string& url,
                       const std::string& uid,
                       const std::string& token,
                       const std::string& ticket,
                       GameType game)
{
    return retcode(post(url, { { "app_id", int(game) },
                               { "device", deviceId() },
                               { "ticket", ticket },
                               { "payload",
                                 { { "proto", "Account" },
                                   { "raw", Json{ { "uid", uid }, { "token", token } }.dump() } } } })) == 0;
}
std::pair<int, GeetestData> MhyApi::createCaptcha(const std::string& mobile, const std::string& aigis)
{
    const auto phone = encrypt(mobile), area = encrypt("+86");
    if (phone.empty() || area.empty())
        return { -1, {} };
    const auto body = Json{ { "area_code", area }, { "mobile", phone } }.dump();
    auto headers = requestHeaders();
    headers["DS"] = dataSign(body, "");
    if (!aigis.empty())
        headers["X-Rpc-Aigis"] = aigis;
    const auto response = request("POST", passport + "loginByMobileCaptcha", body, headers);
    const auto data = response.json();
    const int code = retcode(data);
    GeetestData result;
    if (code == 0)
        result.action_type = stringField(field(data, "data"), "action_type");
    if (code == -3101)
    {
        const auto a = parseJson(response.header("X-Rpc-Aigis"));
        const auto c = parseJson(stringField(a, "data"));
        result.session_id = stringField(a, "session_id");
        result.mmt_type = intValue(field(a, "mmt_type"), 0);
        result.gt = stringField(c, "gt");
        result.challenge = stringField(c, "challenge");
        result.GeeTestType = ServerType::Official;
    }
    return { code, result };
}
MobileResult MhyApi::mobileLogin(const std::string& action, const std::string& mobile, const std::string& captcha)
{
    const auto body = Json{
        { "area_code", encrypt("+86") },
        { "action_type", action },
        { "captcha", captcha },
        { "mobile", encrypt(mobile) }
    }.dump();
    auto headers = requestHeaders();
    headers["DS"] = dataSign(body, "");
    const auto data = request("POST", passport + "loginByMobileCaptcha", body, headers).json();
    const int code = retcode(data);
    const auto t = tokens(field(data, "data"));
    return { code == 0 && !t.valid() ? -1 : code, t };
}
std::string MhyApi::comboSign(const Json& value)
{
    std::string body;
    for (const auto& [k, v] : value.items())
        if (k != "sign")
        {
            if (!body.empty())
                body += "&";
            body += k + "=" + textValue(v, v.dump());
        }
    return HmacSha256(body, "0ebc517adb1b62c6b408df153331f9aa");
}
std::tuple<int, std::string, std::string, std::string> MhyApi::bh3Login(const std::string& uid, const std::string& key)
{
    Json body = { { "device", bh3Device },
                  { "app_id", 1 },
                  { "channel_id", 14 },
                  { "data", Json{ { "access_key", key }, { "uid", uid } }.dump() } };
    body["sign"] = comboSign(body);
    const auto data = post(api::mhy::bh3::v2_login.c_str(), body);
    const int code = retcode(data);
    const auto& p = field(data, "data");
    auto open = stringField(p, "open_id"), token = stringField(p, "combo_token"), combo = stringField(p, "combo_id");
    if (code != 0 || open.empty() || token.empty() || combo.empty())
        return { code == 0 ? -1 : code, {}, {}, {} };
    return { 0, open, token, combo };
}
ScanRet MhyApi::scanCheck(const std::string& ticket)
{
    return retcode(post(api::mhy::bh3::qrcode_scan.c_str(),
                        { { "app_id", "1" }, { "device", bh3Device }, { "ticket", ticket }, { "ts", now() } })) == 0 ?
               ScanRet::SUCCESS :
               ScanRet::FAILURE_1;
}
ScanRet
MhyApi::scanConfirm(const std::string& ticket, const std::string& uid, const std::string& key, const std::string& name)
{
    auto [code, open, token, combo] = bh3Login(uid, key);
    if (code != 0)
        return ScanRet::FAILURE_2;
    // Same public dispatch dependency as both existing implementations; never sends credentials.
    static std::mutex mutex;
    static std::string cached;
    std::string oa;
    {
        const std::lock_guard lock(mutex);
        if (cached.empty())
        {
            auto r = request("GET", "https://api.v6qbb.cloud/get_bh3_bilibili_oa");
            if (r.ok())
                cached = r.body;
        }
        oa = cached;
    }
    if (oa.empty())
        return ScanRet::FAILURE_2;
    Json raw = { { "heartbeat", false },    { "open_id", open },    { "device_id", bh3Device },
                 { "app_id", "1" },         { "channel_id", "14" }, { "combo_token", token },
                 { "asterisk_name", name }, { "combo_id", combo },  { "account_type", "2" } };
    Json ext = { { "data",
                   { { "accountType", "2" },
                     { "accountID", "" },
                     { "c", open },
                     { "accountToken", token },
                     { "dispatch", oa } } } };
    const auto data = post(api::mhy::bh3::qrcode_confirm.c_str(),
                           { { "device", bh3Device },
                             { "app_id", 1 },
                             { "ts", now() },
                             { "ticket", ticket },
                             { "payload", { { "proto", "Combo" }, { "raw", raw.dump() }, { "ext", ext.dump() } } } });
    return retcode(data) == 0 ? ScanRet::SUCCESS : ScanRet::FAILURE_2;
}
std::string MhyApi::biliSign(Json data)
{
    data["timestamp"] = std::to_string(now());
    data["client_timestamp"] = data["timestamp"];
    std::string body, sign;
    for (const auto& [k, v] : data.items())
    {
        if (k == "sign")
            continue;
        const auto value = textValue(v, v.dump());
        sign += value;
        // Escape reserved form separators; the RSA base64 '+' and '=' must survive.
        const auto rendered = k == "pwd" ? QUrl::toPercentEncoding(QString::fromStdString(value)).toStdString() : value;
        if (!body.empty())
            body += "&";
        body += k + "=" + rendered;
    }
    return body + "&sign=" + Md5(sign + "dbf8f1b4496f430b8a3c0f436a35b931");
}
BiliLogin MhyApi::biliUser(const std::string& uid, const std::string& key)
{
    auto data = Json::parse(BiliParams::userinfoParam);
    data["uid"] = uid;
    data["access_key"] = key;
    const auto result = request("POST", bili + "user.info", biliSign(data), biliHeaders()).json();
    return { retcode(result, "code"), {}, uid, key, stringField(result, "uname") };
}
BiliLogin MhyApi::biliPassword(const std::string& account,
                               const std::string& password,
                               const GeetestData& captcha,
                               const Json& validation)
{
    const auto rsa = request("POST", bili + "rsa", biliSign(Json::parse(BiliParams::rsaParam)), biliHeaders()).json();
    const auto encrypted = rsaEncrypt(stringField(rsa, "hash") + password, stringField(rsa, "rsa_key"));
    if (encrypted.empty())
        return { -1, "无法获取登录公钥" };
    auto data = Json::parse(BiliParams::loginParam);
    data["access_key"] = "";
    data["gt_user_id"] = captcha.session_id;
    data["uid"] = "";
    data["challenge"] = stringField(validation, "geetest_challenge");
    data["user_id"] = account;
    const auto validate = stringField(validation, "geetest_validate");
    data["validate"] = validate;
    data["seccode"] = validate.empty() ? "" : validate + "|jordan";
    data["pwd"] = encrypted;
    const auto info = request("POST", bili + "login", biliSign(data), biliHeaders()).json();
    const int code = retcode(info, "code");
    if (code != 0)
        return { code, stringField(info, "message", "登录失败") };
    const auto uid = stringField(info, "uid"), key = stringField(info, "access_key");
    if (uid.empty() || key.empty())
        return { -1, "登录响应缺少凭据" };
    auto user = biliUser(uid, key);
    return { 0, {}, uid, key, user.name };
}
GeetestData MhyApi::biliCaptcha()
{
    const auto info =
        request("POST", bili + "start_captcha", biliSign(Json::parse(BiliParams::captchaParam)), biliHeaders()).json();
    GeetestData result;
    result.gt = stringField(info, "gt");
    result.challenge = stringField(info, "challenge");
    result.session_id = stringField(info, "gt_user_id");
    result.GeeTestType = ServerType::BH3_BiliBili;
    return result;
}
AccountCheck MhyApi::checkAccount(const Json& account)
{
    const auto uid = stringField(account, "uid"), type = stringField(account, "type"),
               key = stringField(account, "access_key");
    if (!validUid(uid))
        return { false, "UID异常", {} };
    if (type == "官服")
    {
        const bool ok = checkStoken(key, stringField(account, "mid"));
        return { ok, ok ? "有效" : "失效", {} };
    }
    if (type == "崩坏3B服")
    {
        const auto user = biliUser(uid, key);
        return { user.code == 0, user.code == 0 ? "有效" : "失效", user.name };
    }
    return { false, "未知类型", {} };
}
