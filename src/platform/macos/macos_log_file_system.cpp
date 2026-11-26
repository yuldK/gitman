#include "platform/win32/win32_log_file_system.h"

#include "platform/macos/posix_file.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <string>

// `platform/win32/win32_log_file_system.h`의 macOS 구현이다. 로그 폴더는 문서 옆에 서므로 다른 사용자도 읽는 보통 폴더
// 권한(0755)이다. 덧붙이기는 `O_APPEND`라 다른 프로세스가 같은 파일을 열어도 끝에 이어 쓴다 (Win32의 FILE_APPEND_DATA 자리).
namespace gitman::win32 {
    bool log_file_system::create_directories(const std::u8string_view path) noexcept
    {
        int error { 0 };
        return macos::create_directory_tree(path, error, 0755);
    }

    bool log_file_system::file_exists(const std::u8string_view path) noexcept
    {
        int error { 0 };
        return macos::stat_path_type(path, error) != macos::path_type::missing;
    }

    bool log_file_system::append_file(const std::u8string_view path, const std::u8string_view bytes) noexcept
    {
        try
        {
            const std::string text { macos::to_narrow(path) };
            if (text.empty() || text.find('\0') != std::string::npos)
                return false;
            const macos::unique_fd file { ::open(text.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644) };
            if (file.valid() == false)
                return false;
            return macos::write_all(file.get(), bytes.data(), bytes.size());
        }
        catch (...)
        {
            return false;
        }
    }
} // namespace gitman::win32
