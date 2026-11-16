#pragma once
#include "ApiDefs.hpp"
#include "Network.h"
#include <tuple>
#include <optional>
#include <QString>
struct PassportTokens
{
    std::string token, mid, aid;
    bool valid() const { return !token.empty() && !mid.empty() && !aid.empty(); }
};
struct QrLogin
{
    int code = -1;
    std::string url, ticket;
};
struct QrState
{
    LoginQRCodeState state = LoginQRCodeState::Expired;
    PassportTokens tokens;
};
struct MobileResult
{
    int code = -1;
    PassportTokens tokens;
};
struct BiliLogin
{
    int code = -1;
    std::string message, uid, accessKey, name;
};
struct AccountCheck
{
    bool valid = false;
    std::string status = "失效", name;
};
class MhyApi
{
public:
    explicit MhyApi(HttpTransport& http = defaultHttp(), const std::atomic_bool* cancelled = nullptr) :
        http_(http), cancelled_(cancelled)
    {
    }
    static std::string deviceId();
    static Headers requestHeaders();
    static std::string dataSign(const std::string& body, const std::string& query);
    static std::string encrypt(const std::string& text);
    static std::string comboSign(const Json& value);
    QrLogin createQr();
    QrState queryQr(const std::string& ticket);
    std::string userName(const std::string& uid);
    std::tuple<int, std::string, std::string> stokenByGameToken(const std::string& uid, const std::string& gameToken);
    std::pair<int, std::string> gameTokenByStoken(const std::string& stoken, const std::string& mid);
    bool checkStoken(const std::string& stoken, const std::string& mid);
    std::string pandaScan(const std::string& url, const std::string& ticket, GameType game);
    bool passportLogin(const std::string& qr, const std::string& stoken, const std::string& mid, bool confirm);
    bool scanQr(const std::string& url, const std::string& ticket, GameType game);
    bool confirmQr(const std::string& url,
                   const std::string& uid,
                   const std::string& token,
                   const std::string& ticket,
                   GameType game);
    std::pair<int, GeetestData> createCaptcha(const std::string& mobile, const std::string& aigis = {});
    MobileResult mobileLogin(const std::string& action, const std::string& mobile, const std::string& captcha);
    std::tuple<int, std::string, std::string, std::string> bh3Login(const std::string& uid, const std::string& key);
    ScanRet scanCheck(const std::string& ticket);
    ScanRet
    scanConfirm(const std::string& ticket, const std::string& uid, const std::string& key, const std::string& name);
    BiliLogin biliUser(const std::string& uid, const std::string& key);
    BiliLogin biliPassword(const std::string& account,
                           const std::string& password,
                           const GeetestData& captcha = {},
                           const Json& validation = {});
    GeetestData biliCaptcha();
    static std::string biliSign(Json value);
    AccountCheck checkAccount(const Json& account);

private:
    HttpResponse
    request(std::string method, std::string url, std::string body = {}, Headers headers = {}, Headers query = {});
    Json post(const std::string& url, const Json& body, Headers headers = {});
    HttpTransport& http_;
    const std::atomic_bool* cancelled_;
};
