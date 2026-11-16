#pragma once
#include "ApiDefs.hpp"
#include "LiveStreamLink.h"
#include <algorithm>
#include <functional>
enum class ConnectionEnd
{
    Ended,
    Stopped,
    Fatal
};
struct RetryPolicy
{
    int maximum = 10;
    static int delaySeconds(int attempt) { return std::min(2 * (1 << std::min(std::max(0, attempt - 1), 5)), 60); }
};
// Injectable I/O and waits keep outage/cancellation tests deterministic and offline.
inline ScanRet monitorConnections(const std::function<bool()>& stopped,
                                  const std::function<ConnectionEnd()>& consume,
                                  const std::function<LiveStreamStatus()>& refresh,
                                  const std::function<bool(int)>& wait,
                                  const std::function<void(int, int)>& report = {},
                                  RetryPolicy policy = {})
{
    auto state = ConnectionEnd::Ended;
    if (!stopped())
        state = consume();
    if (stopped() || state == ConnectionEnd::Stopped)
        return ScanRet::UNKNOW;
    if (state == ConnectionEnd::Fatal)
        return ScanRet::STREAMERROR;
    for (int attempt = 1; attempt <= policy.maximum && !stopped(); ++attempt)
    {
        const int delay = RetryPolicy::delaySeconds(attempt);
        if (report)
            report(attempt, delay);
        if (!wait(delay) || stopped())
            return ScanRet::UNKNOW;
        const auto status = refresh();
        if (stopped())
            return ScanRet::UNKNOW;
        if (status == LiveStreamStatus::NotLive || status == LiveStreamStatus::Absent)
            return ScanRet::LIVESTOP;
        if (status != LiveStreamStatus::Normal)
            continue;
        state = consume();
        if (stopped() || state == ConnectionEnd::Stopped)
            return ScanRet::UNKNOW;
        if (state == ConnectionEnd::Fatal)
            return ScanRet::STREAMERROR;
    }
    return stopped() ? ScanRet::UNKNOW : ScanRet::LIVESTOP;
}
