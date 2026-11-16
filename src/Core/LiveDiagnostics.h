#pragma once
#include "LiveStreamLink.h"
#include <array>
#include <cstdint>
#include <opencv2/core.hpp>

using FrameHash = std::array<uint64_t, 4>;
struct TimedFrame
{
    double wall = 0, media = 0;
    FrameHash hash{};
};
FrameHash frameHash(const cv::Mat& image);
Json alignmentCurve(const std::vector<TimedFrame>& a, const std::vector<TimedFrame>& b);
Json inspectLive(const std::string& room, int quality = 0, bool includeUrls = false);
Json measureLive(const std::string& room, int quality, int seconds, int repeats, int limit);
Json compareLive(const std::string& room, int quality, int seconds, bool anchors = false);
Json measureFile(const std::string& path, int seconds);
