#include "ConfigDate.h"
#include "Paths.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>
#include <stdexcept>
Json ConfigDate::defaults()
{
    return { { "auto_exit", false },
             { "auto_login", false },
             { "auto_start", false },
             { "account", Json::array() },
             { "last_account", 0 },
             { "live_room_id", "" },
             { "live_room_ids", Json::array() },
             { "live_cdn_probe", true },
             { "num", 0 } };
}
Json ConfigDate::normalize(Json v)
{
    if (!v.is_object())
        throw std::runtime_error("配置文件根节点必须是对象");
    auto b = defaults();
    for (auto& [k, x] : v.items())
        b[k] = x;
    if (!b["account"].is_array())
        throw std::runtime_error("账号列表格式错误");
    for (auto& a : b["account"])
    {
        if (!a.is_object())
            throw std::runtime_error("账号记录格式错误");
        for (const auto k : { "uid", "name", "type", "access_key", "mid", "note" })
            a[k] = stringField(a, k);
    }
    const auto count = std::clamp<long long>(intValue(field(v, "num"), b["account"].size()), 0, b["account"].size());
    b["num"] = count;
    auto last = intValue(b["last_account"], 0);
    b["last_account"] = last >= 0 && last <= count ? last : 0;
    for (const auto k : { "auto_exit", "auto_login", "auto_start", "live_cdn_probe" })
        if (!b[k].is_boolean())
            b[k] = k == std::string("live_cdn_probe");
    if (!b["live_room_ids"].is_array())
        b["live_room_ids"] = Json::array();
    Json rooms = Json::array();
    for (const auto& x : b["live_room_ids"])
    {
        auto room = QString::fromStdString(textValue(x)).trimmed().toStdString();
        if (!room.empty() && std::find(rooms.begin(), rooms.end(), room) == rooms.end() && rooms.size() < 5)
            rooms.push_back(room);
    }
    b["live_room_ids"] = rooms;
    b["live_room_id"] = stringField(b, "live_room_id");
    return b;
}
ConfigDate::ConfigDate(QString path) : path_(path.isEmpty() ? Paths::configDir() + "/userinfo.json" : std::move(path))
{
    QFile file(path_);
    if (!file.exists())
    {
        data_ = defaults();
        save(data_);
        return;
    }
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("无法读取配置文件");
    auto bytes = file.readAll();
    file.close();
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes.remove(0, 3);
    const auto parsed = parseJson(bytes.toStdString());
    data_ = normalize(parsed);
    if (data_ != parsed)
        save(data_);
}
Json ConfigDate::snapshot() const
{
    const std::lock_guard lock(mutex_);
    return data_;
}
void ConfigDate::save(const Json& v)
{
    if (!QDir().mkpath(QFileInfo(path_).absolutePath()))
        throw std::runtime_error("无法创建配置目录");
    QSaveFile file(path_);
    const auto bytes = QByteArray::fromStdString(v.dump(4));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        throw std::runtime_error("配置保存失败，原文件已保留");
}
void ConfigDate::update(const std::function<void(Json&)>& action)
{
    const std::lock_guard lock(mutex_);
    auto next = data_;
    action(next);
    next = normalize(next);
    save(next);
    data_ = std::move(next);
}
void ConfigDate::reset()
{
    update([](Json& d) { d = defaults(); });
}
int ConfigDate::addAccount(const Json& a)
{
    int index = -1;
    update([&](Json& d) {
        auto& accounts = d["account"];
        const int count = intValue(d["num"], 0);
        for (int i = 0; i < count; ++i)
            if (stringField(accounts[i], "uid") == stringField(a, "uid") &&
                stringField(accounts[i], "type") == stringField(a, "type"))
                return;
        accounts.insert(accounts.begin() + count, a);
        index = count;
        d["num"] = count + 1;
    });
    return index;
}
bool ConfigDate::deleteAccount(int row)
{
    bool removed = false;
    update([&](Json& d) {
        const int count = intValue(d["num"], 0);
        if (row < 0 || row >= count)
            return;
        d["account"].erase(d["account"].begin() + row);
        d["num"] = count - 1;
        const int last = intValue(d["last_account"], 0);
        d["last_account"] = last == row + 1 ? 0 : last > row + 1 ? last - 1 : last;
        if (last == row + 1)
            d["auto_start"] = false;
        removed = true;
    });
    return removed;
}
void ConfigDate::rememberRoom(const std::string& room)
{
    const auto text = QString::fromStdString(room).trimmed().toStdString();
    if (text.empty())
        return;
    update([&](Json& d) {
        Json rooms = Json::array({ text });
        for (const auto& x : d["live_room_ids"])
            if (x != text && rooms.size() < 5)
                rooms.push_back(x);
        d["live_room_ids"] = rooms;
        d["live_room_id"] = text;
    });
}
