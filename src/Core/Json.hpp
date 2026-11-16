#pragma once
#include <nlohmann/json.hpp>
#include <string>
// Signatures use the Python client's insertion order.
using Json = nlohmann::ordered_json;
inline std::string textValue(const Json& v, const std::string& fallback = {})
{
    if (v.is_string())
        return v.get<std::string>();
    if (v.is_number() || v.is_boolean())
        return v.dump();
    return fallback;
}
inline const Json& field(const Json& v, const char* key)
{
    static const Json empty;
    const auto it = v.is_object() ? v.find(key) : v.end();
    return it == v.end() ? empty : *it;
}
inline std::string stringField(const Json& v, const char* key, const std::string& fallback = {})
{
    return textValue(field(v, key), fallback);
}
inline long long intValue(const Json& v, long long fallback = -1)
{
    try
    {
        if (v.is_number_integer())
            return v.get<long long>();
        if (v.is_string())
        {
            const auto s = v.get<std::string>();
            size_t used = 0;
            const auto n = std::stoll(s, &used);
            if (used == s.size())
                return n;
        }
    }
    catch (...)
    {
    }
    return fallback;
}
inline Json parseJson(const std::string& text)
{
    auto v = Json::parse(text, nullptr, false);
    return v.is_discarded() ? Json() : v;
}
