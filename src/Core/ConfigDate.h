#pragma once
#include "Json.hpp"
#include <QString>
#include <functional>
#include <mutex>
class ConfigDate
{
public:
    explicit ConfigDate(QString path = {});
    static Json defaults();
    static Json normalize(Json value);
    Json snapshot() const;
    void update(const std::function<void(Json&)>& action);
    void reset();
    int addAccount(const Json& account);
    bool deleteAccount(int row);
    void rememberRoom(const std::string& room);
    QString path() const { return path_; }

private:
    void save(const Json& value);
    QString path_;
    mutable std::mutex mutex_;
    Json data_;
};
