#pragma once

#include <ctime>

namespace gitman {
    // `time_t`를 달력 시각으로 나눈다. 성공하면 참이다. C 표준의 `localtime`·`gmtime`은 공유 버퍼를 돌려줘 thread에
    // 안전하지 않으므로 OS의 재진입 판을 쓴다 — Windows는 `_s`(인자 순서가 거꾸로이고 오류 코드를 돌려준다), POSIX는 `_r`이다.
    [[nodiscard]] inline bool local_calendar_time(const std::time_t seconds, std::tm& parts) noexcept
    {
#if defined(_WIN32)
        return localtime_s(&parts, &seconds) == 0;
#else
        return localtime_r(&seconds, &parts) != nullptr;
#endif
    }

    [[nodiscard]] inline bool utc_calendar_time(const std::time_t seconds, std::tm& parts) noexcept
    {
#if defined(_WIN32)
        return gmtime_s(&parts, &seconds) == 0;
#else
        return gmtime_r(&seconds, &parts) != nullptr;
#endif
    }
} // namespace gitman
