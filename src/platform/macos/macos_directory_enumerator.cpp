#include "platform/win32/win32_directory_enumerator.h"

#include "domain/path_syntax.h"
#include "domain/utf8_text.h"
#include "platform/macos/posix_file.h"

#include <dirent.h>
#include <sys/stat.h>

#include <cerrno>
#include <string>
#include <utility>

// `platform/win32/win32_directory_enumerator.h`의 macOS 구현이다. 심볼릭 링크를 Win32의 reparse point 자리에 둔다 — 탐색
// 정책은 판정 없이 빼고 그 까닭을 목록에 남긴다. 폴더를 가리키는 링크는 Windows의 junction처럼 `is_directory`도 참이다
// (대상을 들여다보지 않고 종류만 본다). 그렇지 않으면 탐색이 폴더가 아닌 항목으로 보고 아무 표시 없이 건너뛴다.
namespace gitman::win32 {
    namespace {
        class directory_handle
        {
        public:
            explicit directory_handle(DIR* const value) noexcept
                : value_ { value }
            {}

            directory_handle(const directory_handle&) = delete;
            directory_handle& operator=(const directory_handle&) = delete;

            ~directory_handle()
            {
                if (value_ != nullptr)
                    static_cast<void>(::closedir(value_));
            }

            [[nodiscard]] DIR* get() const noexcept
            {
                return value_;
            }

        private:
            DIR* value_ { nullptr };
        };

        class posix_directory_enumerator final : public directory_enumerator
        {
        public:
            [[nodiscard]] directory_listing enumerate(const std::u8string_view absolute_directory) const noexcept override
            {
                return enumerate_directory(absolute_directory);
            }
        };
    } // namespace

    directory_listing enumerate_directory(const std::u8string_view absolute_directory) noexcept
    {
        try
        {
            directory_listing listing {};
            // 계약 위반은 OS까지 가지 않고 여기서 끝낸다. 오류 번호가 없는 실패는 호출 형식의 문제라는 뜻이다.
            if (is_absolute_path(absolute_directory) == false || absolute_directory.find(char8_t {}) != std::u8string_view::npos)
                return listing;

            const std::string directory { macos::to_narrow(absolute_directory) };
            const directory_handle handle { ::opendir(directory.c_str()) };
            if (handle.get() == nullptr)
            {
                listing.native_error = static_cast<std::uint32_t>(errno);
                return listing;
            }

            while (true)
            {
                errno = 0;
                const dirent* const entry_data { ::readdir(handle.get()) };
                if (entry_data == nullptr)
                {
                    // 중간에 끊긴 목록을 성공으로 보고하면 누락된 자식이 조용히 사라진다.
                    if (errno != 0)
                    {
                        listing.native_error = static_cast<std::uint32_t>(errno);
                        return listing;
                    }
                    break;
                }
                const std::string_view raw { entry_data->d_name };
                if (raw == "." || raw == "..")
                    continue;
                std::u8string name { macos::to_u8(raw) };
                if (utf8_is_valid(name) == false)
                {
                    ++listing.unreadable_name_count;
                    continue;
                }

                directory_entry entry {};
                unsigned char type { entry_data->d_type };
                if (type == DT_UNKNOWN)
                {
                    // 파일 시스템이 종류를 주지 않으면 링크를 따르지 않고 직접 본다.
                    const std::string child { directory + (directory.ends_with('/') ? "" : "/") + std::string { raw } };
                    struct stat info {};
                    if (::lstat(child.c_str(), &info) == 0)
                        type = S_ISLNK(info.st_mode) ? DT_LNK : (S_ISDIR(info.st_mode) ? DT_DIR : DT_REG);
                }
                bool link_to_directory { false };
                if (type == DT_LNK)
                {
                    const std::string child { directory + (directory.ends_with('/') ? "" : "/") + std::string { raw } };
                    struct stat target {};
                    link_to_directory = ::stat(child.c_str(), &target) == 0 && S_ISDIR(target.st_mode);
                }
                entry.name = std::move(name);
                entry.is_reparse_point = type == DT_LNK;
                entry.is_directory = type == DT_DIR || link_to_directory;
                listing.entries.push_back(std::move(entry));
            }
            listing.succeeded = true;
            return listing;
        }
        catch (...)
        {
            directory_listing failed {};
            failed.native_error = static_cast<std::uint32_t>(ENOMEM);
            return failed;
        }
    }

    std::unique_ptr<directory_enumerator> make_directory_enumerator()
    {
        return std::make_unique<posix_directory_enumerator>();
    }
} // namespace gitman::win32
