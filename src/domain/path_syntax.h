#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace gitman {
    // Win32 API 없이 어휘적으로만 절대 경로를 판정한다. `C:\`와 `C:/`, `\\server\share`,
    // `\\?\C:\`를 절대 경로로 보고 `C:relative`, `\rooted`, 빈 값은 거부한다.
    //
    // 프로세스 요청 검증과 문서 `settings`의 실행 파일 경로 검증이 같은 규칙을 써야
    // 하므로 도메인에 둔다. filesystem을 조회하지 않으므로 존재 여부는 알 수 없다.
    [[nodiscard]] bool is_absolute_windows_path(std::u8string_view path) noexcept;

    // 경로의 마지막 구성 요소를 뺀 디렉터리다. 문서 경로에서 문서가 있는 폴더를
    // 얻는 데 쓴다. 구분자가 없으면 빈 값이다.
    [[nodiscard]] std::u8string_view windows_parent_directory(std::u8string_view path) noexcept;

    // `base_directory` 기준의 상대 경로다. filesystem을 조회하지 않는 어휘 계산이며
    // 대소문자를 구분하지 않는다(Windows 규칙). 뿌리(drive·share)가 다르거나 둘 중
    // 하나가 절대 경로가 아니면 원본을 그대로 돌려준다. 같은 위치면 `.`이다.
    [[nodiscard]] std::u8string relative_windows_path(std::u8string_view path, std::u8string_view base_directory);

    // ---- 이 OS의 경로 규칙
    // 앱이 돌고 있는 OS의 규칙이다. Windows에서는 위의 Windows 규칙과 같은 값을 내고, macOS(POSIX)에서는 `/`가 유일한
    // 구분자이며 `/`로 시작하는 경로가 절대 경로다 (`\`는 파일 이름에 쓸 수 있는 글자다). 경로를 받고 짓는 계층은 이
    // 이름들만 쓰고 OS를 직접 묻지 않는다 (ADR-009).

#if defined(_WIN32)
    // 경로를 지을 때 넣는 구분자다.
    inline constexpr char8_t native_path_separator { u8'\\' };
    // `PATH` 환경 변수의 항목 구분자다.
    inline constexpr char8_t path_list_separator { u8';' };
    // 구분자 목록 문자열이다 (`find_last_of`에 넘긴다).
    inline constexpr std::u8string_view native_path_separators { u8"\\/" };
#else
    inline constexpr char8_t native_path_separator { u8'/' };
    inline constexpr char8_t path_list_separator { u8':' };
    inline constexpr std::u8string_view native_path_separators { u8"/" };
#endif

    // 뿌리의 길이다. 끝 구분자를 지울 때 이보다 짧게 줄이지 않는다. Windows는 `C:\`의 3, POSIX는 `/`의 1이다.
#if defined(_WIN32)
    inline constexpr std::size_t native_root_length { 3 };
#else
    inline constexpr std::size_t native_root_length { 1 };
#endif

    // 경로 구분자인가. Windows는 `\`와 `/` 둘 다, POSIX는 `/`만이다.
    [[nodiscard]] constexpr bool is_native_path_separator(const char8_t value) noexcept
    {
#if defined(_WIN32)
        return value == u8'\\' || value == u8'/';
#else
        return value == u8'/';
#endif
    }

    // 이 OS의 절대 경로인가. Windows는 `is_absolute_windows_path`이고 POSIX는 `/`로 시작하는 경로다.
    [[nodiscard]] bool is_absolute_path(std::u8string_view path) noexcept;
    // 이 OS의 `windows_parent_directory`다. POSIX에서 뿌리 바로 아래(`/repo`)의 부모는 `/`다.
    [[nodiscard]] std::u8string_view parent_directory(std::u8string_view path) noexcept;
    // 이 OS의 `relative_windows_path`다. POSIX는 구성 요소를 글자 그대로 비교하고 `/`로 잇는다.
    [[nodiscard]] std::u8string relative_path(std::u8string_view path, std::u8string_view base_directory);
    // 폴더와 이름을 이 OS의 구분자로 잇는다. 폴더가 이미 구분자로 끝나면 하나만 둔다. 폴더가 비면 이름만이다.
    [[nodiscard]] std::u8string join_native_path(std::u8string_view directory, std::u8string_view name);

    // 화면에 그릴 경로다. 구분자를 `/`로 통일한다 (theme-and-banner-menu-design
    // T2). 표시 전용이며 저장·프로세스 인자·셸 실행에는 쓰지 않는다 — Win32 파일
    // dialog의 초기 폴더처럼 `/`를 받지 못하는 소비자가 있다.
    [[nodiscard]] std::u8string to_display_path(std::u8string_view path);
} // namespace gitman
