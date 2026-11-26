#include "platform/win32/win32_vcs_file_probe.h"

#include "platform/macos/posix_file.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <string>

// `platform/win32/win32_vcs_file_probe.h`의 macOS 구현이다. 경로는 링크를 따라 본다 (Win32의 `GetFileAttributesW`와 같다).
namespace gitman::win32 {
    namespace {
        class posix_vcs_file_probe final : public vcs_file_probe
        {
        public:
            [[nodiscard]] vcs_path_kind probe(const std::u8string_view absolute_path) const noexcept override
            {
                return probe_vcs_path(absolute_path);
            }

            [[nodiscard]] vcs_file_content read_prefix(const std::u8string_view absolute_path, const std::size_t maximum_bytes) const noexcept override
            {
                return read_vcs_file_prefix(absolute_path, maximum_bytes);
            }
        };
    } // namespace

    vcs_path_kind probe_vcs_path(const std::u8string_view absolute_path) noexcept
    {
        int error { 0 };
        switch (macos::stat_path_type(absolute_path, error))
        {
        case macos::path_type::directory:
            return vcs_path_kind::directory;
        case macos::path_type::file:
        case macos::path_type::other:
            return vcs_path_kind::file;
        case macos::path_type::missing:
            break;
        }
        return vcs_path_kind::missing;
    }

    std::optional<std::u8string> find_environment_variable(const std::u8string_view name) noexcept
    {
        try
        {
            if (name.empty() || name.find(u8'=') != std::u8string_view::npos || name.find(char8_t {}) != std::u8string_view::npos)
                return std::nullopt;
            return macos::environment_value(name);
        }
        catch (...)
        {
            return std::nullopt;
        }
    }

    std::u8string read_environment_variable(const std::u8string_view name) noexcept
    {
        try
        {
            return find_environment_variable(name).value_or(std::u8string {});
        }
        catch (...)
        {
            return {};
        }
    }

    vcs_tool_environment current_vcs_tool_environment() noexcept
    {
        try
        {
            vcs_tool_environment environment {};
            environment.path_environment = read_environment_variable(u8"PATH");
            // Finder·Dock에서 띄운 앱은 launchd의 짧은 `PATH`(`/usr/bin:/bin:/usr/sbin:/sbin`)를 받는다. 패키지 관리자의
            // 자리는 거기 없으므로 Windows의 Program Files처럼 마지막 순서로 본다 (Apple Silicon Homebrew, Intel Homebrew, MacPorts).
            environment.program_files_directories = {
                std::u8string { u8"/opt/homebrew" },
                std::u8string { u8"/usr/local" },
                std::u8string { u8"/opt/local" },
            };
            return environment;
        }
        catch (...)
        {
            return {};
        }
    }

    vcs_file_content read_vcs_file_prefix(const std::u8string_view absolute_path, const std::size_t maximum_bytes) noexcept
    {
        try
        {
            vcs_file_content content {};
            content.kind = probe_vcs_path(absolute_path);
            if (content.kind != vcs_path_kind::file)
                return content;

            const std::string text { macos::to_narrow(absolute_path) };
            const macos::unique_fd file { ::open(text.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK) };
            if (file.valid() == false)
            {
                content.kind = vcs_path_kind::missing;
                return content;
            }

            // 상한보다 1 byte 더 읽어 잘렸는지 안다.
            std::u8string bytes(std::min(maximum_bytes, std::size_t { 64u * 1024u }) + 1u, u8'\0');
            std::size_t filled { 0 };
            while (true)
            {
                if (filled == bytes.size())
                {
                    if (bytes.size() > maximum_bytes)
                        break;
                    bytes.resize(std::min(maximum_bytes + 1u, bytes.size() * 2u));
                }
                const ssize_t count { ::read(file.get(), bytes.data() + filled, bytes.size() - filled) };
                if (count < 0)
                {
                    if (errno == EINTR)
                        continue;
                    content.kind = vcs_path_kind::missing;
                    content.bytes.clear();
                    return content;
                }
                if (count == 0)
                    break;
                filled += static_cast<std::size_t>(count);
            }
            if (filled > maximum_bytes)
            {
                filled = maximum_bytes;
                content.truncated = true;
            }
            bytes.resize(filled);
            content.bytes = std::move(bytes);
            return content;
        }
        catch (...)
        {
            return { vcs_path_kind::missing, {}, false };
        }
    }

    std::unique_ptr<vcs_file_probe> make_vcs_file_probe()
    {
        return std::make_unique<posix_vcs_file_probe>();
    }
} // namespace gitman::win32
