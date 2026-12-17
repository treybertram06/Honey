#pragma once

#include <chrono>
#include <ctime>
#include <string>

namespace Honey::TimeUtils {

    // `time` in the local time zone, formatted with strftime (e.g. "%H:%M:%S").
    inline std::string format_local(std::chrono::system_clock::time_point time, const char* format) {
        const std::time_t t = std::chrono::system_clock::to_time_t(time);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char buf[64];
        return std::string(buf, std::strftime(buf, sizeof(buf), format, &tm));
    }
}
