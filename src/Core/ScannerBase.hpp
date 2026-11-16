#pragma once
#include "ApiDefs.hpp"
#include "Network.h"
#include <optional>
struct GameQr
{
    GameType game = GameType::UNKNOW;
    std::string ticket, scanUrl, confirmUrl;
};
inline std::optional<GameQr> parseGameQr(const std::string& text)
{
    auto ticket = urlParam(text, "ticket");
    if (ticket.empty())
        ticket = urlParam(text, "tk");
    if (ticket.empty())
        return {};
    auto biz = urlParam(text, "biz_key");
    if (biz.empty())
        biz = urlParam(text, "game_biz");
    const auto app = urlParam(text, "app_id");
    GameType game = GameType::UNKNOW;
    for (const auto& [key, id] :
         std::initializer_list<std::pair<const char*, GameType>>{ { "bh3_cn", GameType::Honkai3 },
                                                                  { "hk4e_cn", GameType::Genshin },
                                                                  { "hkrpg_cn", GameType::HonkaiStarRail },
                                                                  { "nap_cn", GameType::ZenlessZoneZero } })
        if (biz == key)
        {
            game = id;
            break;
        }
    if (game == GameType::UNKNOW)
        for (const auto& [key, id] :
             std::initializer_list<std::pair<const char*, GameType>>{ { "bh3_cn", GameType::Honkai3 },
                                                                      { "hk4e_cn", GameType::Genshin },
                                                                      { "hkrpg_cn", GameType::HonkaiStarRail },
                                                                      { "nap_cn", GameType::ZenlessZoneZero } })
            if (app == std::to_string(int(id)))
            {
                game = id;
                biz = key;
                break;
            }
    if (game == GameType::UNKNOW)
        return {};
    const std::string base = "https://api-sdk.mihoyo.com/" + biz + "/combo/panda/qrcode/";
    return GameQr{ game, ticket, base + "scan", base + "confirm" };
}
inline std::string gameName(GameType type)
{
    switch (type)
    {
    case GameType::Honkai3:
        return "崩坏3";
    case GameType::Genshin:
        return "原神";
    case GameType::HonkaiStarRail:
        return "星穹铁道";
    case GameType::ZenlessZoneZero:
        return "绝区零";
    case GameType::Honkai3_BiliBili:
        return "BiliBili崩坏3";
    default:
        return "未知游戏";
    }
}
