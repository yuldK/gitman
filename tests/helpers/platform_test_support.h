#pragma once

// test가 OS를 묻는 몇 자리를 한곳에 모은다. 계약 test는 두 OS에서 같은 단정을 돌리고, OS마다 다른 값(도우미 실행 파일 이름,
// 시스템 폴더, 환경 변수 쓰기, 열린 handle 수, "파일 없음" 오류 번호)만 여기서 받는다 (ADR-008).
#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <mach-o/dyld.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#endif

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace gitman::test {
#if defined(_WIN32)
    inline constexpr std::u8string_view executable_suffix { u8".exe" };
    // 실행 파일이 없을 때 runner·launcher가 돌려주는 OS 오류 번호다.
    inline constexpr std::uint32_t file_not_found_error { ERROR_FILE_NOT_FOUND };
#else
    inline constexpr std::u8string_view executable_suffix {};
    inline constexpr std::uint32_t file_not_found_error { ENOENT };
#endif

    // 실행 중인 test 실행 파일의 경로다.
    [[nodiscard]] inline std::filesystem::path current_test_executable()
    {
#if defined(_WIN32)
        std::wstring module_path(32768, L'\0');
        const DWORD length { GetModuleFileNameW(nullptr, module_path.data(), static_cast<DWORD>(module_path.size())) };
        REQUIRE(length > 0);
        module_path.resize(static_cast<std::size_t>(length));
        return std::filesystem::path { module_path };
#else
        std::uint32_t size { 0 };
        static_cast<void>(::_NSGetExecutablePath(nullptr, &size));
        std::string path(static_cast<std::size_t>(size) + 1u, '\0');
        REQUIRE(::_NSGetExecutablePath(path.data(), &size) == 0);
        path.resize(std::char_traits<char>::length(path.c_str()));
        return std::filesystem::weakly_canonical(std::filesystem::path { path });
#endif
    }

    // 도우미는 test 실행 파일과 같은 출력 디렉터리에 만들어진다. 경로를 compile definition으로 넘기면 backslash 이스케이프
    // 문제가 생기므로 runtime에 찾는다.
    [[nodiscard]] inline std::u8string test_child_path()
    {
        std::filesystem::path path { current_test_executable() };
        path.replace_filename(std::u8string { u8"gitman_process_test_child" } + std::u8string { executable_suffix });
        REQUIRE(std::filesystem::exists(path));
        return path.u8string();
    }

    // 늘 있는 시스템 폴더다. 작업 폴더가 상관없는 실행에 쓴다 (Windows 폴더, POSIX 뿌리).
    [[nodiscard]] inline std::u8string system_directory()
    {
#if defined(_WIN32)
        std::wstring buffer(MAX_PATH, L'\0');
        const UINT length { GetSystemWindowsDirectoryW(buffer.data(), static_cast<UINT>(buffer.size())) };
        REQUIRE(length > 0);
        buffer.resize(length);
        return std::filesystem::path { buffer }.u8string();
#else
        return std::u8string { u8"/" };
#endif
    }

    // 이 프로세스의 환경 변수를 정하거나(값) 지운다(값 없음). 성공하면 참이다.
    inline bool set_environment_variable(const std::u8string_view name, const std::optional<std::u8string_view> value)
    {
#if defined(_WIN32)
        const std::wstring wide_name { std::filesystem::path { name }.wstring() };
        if (value.has_value() == false)
            return SetEnvironmentVariableW(wide_name.c_str(), nullptr) != FALSE;
        const std::wstring wide_value { std::filesystem::path { *value }.wstring() };
        return SetEnvironmentVariableW(wide_name.c_str(), wide_value.c_str()) != FALSE;
#else
        const std::string narrow_name { reinterpret_cast<const char*>(name.data()), name.size() };
        if (value.has_value() == false)
            return ::unsetenv(narrow_name.c_str()) == 0;
        const std::string narrow_value { reinterpret_cast<const char*>(value->data()), value->size() };
        return ::setenv(narrow_name.c_str(), narrow_value.c_str(), 1) == 0;
#endif
    }

    // 이 프로세스의 환경 변수 값이다. 정의되지 않았으면 값이 없다.
    [[nodiscard]] inline std::optional<std::u8string> environment_variable(const std::u8string_view name)
    {
#if defined(_WIN32)
        const std::wstring wide_name { std::filesystem::path { name }.wstring() };
        std::wstring buffer(32u * 1024u, L'\0');
        SetLastError(ERROR_SUCCESS);
        const DWORD length { GetEnvironmentVariableW(wide_name.c_str(), buffer.data(), static_cast<DWORD>(buffer.size())) };
        if (length == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND)
            return std::nullopt;
        buffer.resize(static_cast<std::size_t>(length));
        return std::filesystem::path { buffer }.u8string();
#else
        const std::string narrow_name { reinterpret_cast<const char*>(name.data()), name.size() };
        const char* const value { std::getenv(narrow_name.c_str()) };
        if (value == nullptr)
            return std::nullopt;
        return std::u8string { reinterpret_cast<const char8_t*>(value) };
#endif
    }

    // test 프로세스의 환경 변수를 잠시 바꾸고 원래대로 되돌린다. 자식 프로세스는 이 값을 부모 환경으로 물려받는다.
    class scoped_environment_variable
    {
    public:
        scoped_environment_variable(const std::u8string_view name, const std::optional<std::u8string_view> value)
            : name_ { name }
            , previous_ { environment_variable(name) }
        {
            set_environment_variable(name_, value);
        }

        ~scoped_environment_variable()
        {
            if (previous_.has_value())
                set_environment_variable(name_, std::u8string_view { *previous_ });
            else
                set_environment_variable(name_, std::nullopt);
        }

        scoped_environment_variable(const scoped_environment_variable&) = delete;
        scoped_environment_variable(scoped_environment_variable&&) = delete;
        scoped_environment_variable& operator=(const scoped_environment_variable&) = delete;
        scoped_environment_variable& operator=(scoped_environment_variable&&) = delete;

    private:
        std::u8string name_ {};
        std::optional<std::u8string> previous_ {};
    };

    // 이 프로세스가 연 handle(Windows)·파일 기술자(POSIX) 수다. 누수 검사가 반복 앞뒤를 견준다.
    [[nodiscard]] inline std::size_t open_handle_count()
    {
#if defined(_WIN32)
        DWORD count { 0 };
        REQUIRE(GetProcessHandleCount(GetCurrentProcess(), &count) != FALSE);
        return static_cast<std::size_t>(count);
#else
        std::size_t count { 0 };
        DIR* const directory { ::opendir("/dev/fd") };
        REQUIRE(directory != nullptr);
        while (::readdir(directory) != nullptr)
            ++count;
        ::closedir(directory);
        return count;
#endif
    }

    // test에 Windows 꼴(`C:\work\repo`, `C:/work/repo`)로 적은 절대 경로를 이 OS의 꼴로 옮긴다.
    //  - Windows에서는 그대로다. test가 원래 보던 값이다.
    //  - POSIX에서는 드라이브를 떼고 `\`를 `/`로 바꾼다: `C:\work\repo` → `/work/repo`. C가 아닌 드라이브는 맨 위 폴더 이름으로
    //    남겨 서로 다른 경로가 같아지지 않게 한다: `D:\bin` → `/d/bin`.
    // 입력과 기대값을 같은 함수로 옮기므로 test의 뜻(어느 경로가 어디로 가는가)은 그대로이고 모양만 그 OS의 것이 된다. 드라이브·UNC처럼
    // Windows 경로 자체의 규칙을 보는 test는 이것을 쓰지 않고 Windows에서만 돈다.
    [[nodiscard]] inline std::u8string native_path(const std::u8string_view windows_path)
    {
#if defined(_WIN32)
        return std::u8string { windows_path };
#else
        std::u8string_view rest { windows_path };
        std::u8string result {};
        if (rest.size() >= 2 && rest[1] == u8':' && ((rest[0] >= u8'A' && rest[0] <= u8'Z') || (rest[0] >= u8'a' && rest[0] <= u8'z')))
        {
            const char8_t drive { static_cast<char8_t>(rest[0] >= u8'A' && rest[0] <= u8'Z' ? rest[0] - u8'A' + u8'a' : rest[0]) };
            if (drive != u8'c')
            {
                result.push_back(u8'/');
                result.push_back(drive);
            }
            rest.remove_prefix(2);
        }
        for (const char8_t value : rest)
            result.push_back(value == u8'\\' ? u8'/' : value);
        if (result.empty())
            result.push_back(u8'/');
        return result;
#endif
    }

    // 이 OS의 실행 파일 이름이다. Windows는 `.exe`를 붙이고 POSIX는 그대로다 (`git` → `git.exe`).
    [[nodiscard]] inline std::u8string native_executable(const std::u8string_view windows_path)
    {
#if defined(_WIN32)
        return std::u8string { windows_path };
#else
        std::u8string result { native_path(windows_path) };
        if (result.size() > 4 && (result.ends_with(u8".exe") || result.ends_with(u8".EXE")))
            result.resize(result.size() - 4);
        return result;
#endif
    }

    // 숫자를 UTF-8 글로 바꾼다 (파일 이름 짓기용).
    [[nodiscard]] inline std::u8string decimal(const std::uint64_t value)
    {
        const std::string text { std::to_string(value) };
        return std::u8string { text.begin(), text.end() };
    }
} // namespace gitman::test
