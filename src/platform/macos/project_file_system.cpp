#include "platform/win32/project_file_system.h"

#include "platform/macos/posix_file.h"

#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// `platform/win32/project_file_system.h`의 macOS 구현이다. 규칙은 Win32 판과 같다: 상대 경로는 문서 폴더 기준으로 펴고,
// `.`·`..`는 글자로만 접으며(심볼릭 링크를 풀지 않는다 — 사용자가 적은 자리를 그대로 보인다), 끝 구분자를 뗀다.
// 구분자는 `/` 하나이고 `\`는 이름의 글자다 — 문서의 상대 경로만 예외다(아래 `resolve_project_path_impl`).
namespace gitman::win32 {
    namespace {
        // 절대 경로를 글자로만 정리한다. `/`를 겹쳐 쓴 것을 하나로, `.`을 지우고, `..`은 앞 구성 요소와 함께 지운다.
        // 뿌리 위의 `..`은 뿌리에 머문다 (POSIX의 `/..`는 `/`다).
        std::u8string normalize_absolute(const std::u8string_view path)
        {
            std::vector<std::u8string_view> components {};
            std::size_t index { 0 };
            while (index < path.size())
            {
                while (index < path.size() && path[index] == u8'/')
                    ++index;
                const std::size_t begin { index };
                while (index < path.size() && path[index] != u8'/')
                    ++index;
                if (index == begin)
                    continue;
                const std::u8string_view component { path.substr(begin, index - begin) };
                if (component == u8".")
                    continue;
                if (component == u8"..")
                {
                    if (components.empty() == false)
                        components.pop_back();
                    continue;
                }
                components.push_back(component);
            }
            std::u8string result {};
            for (const std::u8string_view component : components)
            {
                result.push_back(u8'/');
                result.append(component);
            }
            if (result.empty())
                result.push_back(u8'/');
            return result;
        }

        std::u8string current_directory()
        {
            char buffer[PATH_MAX] {};
            if (::getcwd(buffer, sizeof(buffer)) == nullptr)
                return {};
            return macos::to_u8(buffer);
        }

        // 문서가 든 폴더다. 문서 경로가 상대 경로면 지금 폴더 기준으로 편다.
        std::u8string document_directory(const std::u8string_view document_path)
        {
            std::u8string absolute { absolute_workspace_document_path(document_path) };
            if (absolute.empty() || absolute.front() != u8'/')
                return {};
            const std::size_t slash { absolute.find_last_of(u8'/') };
            if (slash == 0)
                return std::u8string { u8"/" };
            absolute.resize(slash);
            return absolute;
        }

        project_path_resolution invalid_resolution(const std::uint32_t native_error) noexcept
        {
            return { {}, configured_path_state::invalid, native_error };
        }

        project_path_resolution resolve_project_path_impl(const std::u8string_view original_path, const std::u8string_view document_path)
        {
            if (original_path.empty() || original_path.find(char8_t {}) != std::u8string_view::npos)
                return invalid_resolution(static_cast<std::uint32_t>(EINVAL));

            std::u8string absolute_source {};
            if (original_path.front() == u8'/')
                absolute_source = std::u8string { original_path };
            else
            {
                const std::u8string base { document_directory(document_path) };
                if (base.empty())
                    return invalid_resolution(static_cast<std::uint32_t>(EINVAL));
                absolute_source = base;
                if (absolute_source.back() != u8'/')
                    absolute_source.push_back(u8'/');
                // Windows에서 지은 문서의 상대 경로는 `\`로 잇는다 (`..\\repo`). 문서를 두 OS가 함께 쓰도록 상대 경로의 `\`만
                // 구분자로 읽는다. 이름에 `\`가 든 폴더는 상대 경로로 가리킬 수 없고 절대 경로로 적어야 한다 (ADR-009).
                for (const char8_t value : original_path)
                    absolute_source.push_back(value == u8'\\' ? u8'/' : value);
            }

            std::u8string normalized { normalize_absolute(absolute_source) };
            if (normalized.size() >= PATH_MAX)
                return invalid_resolution(static_cast<std::uint32_t>(ENAMETOOLONG));

            int error { 0 };
            const macos::path_type type { macos::stat_path_type(normalized, error) };
            if (type == macos::path_type::missing)
            {
                const std::uint32_t native_error { static_cast<std::uint32_t>(error != 0 ? error : ENOENT) };
                return { std::move(normalized), project_path_state_from_error(native_error), native_error };
            }
            return {
                std::move(normalized),
                type == macos::path_type::directory ? configured_path_state::available : configured_path_state::not_directory,
                std::nullopt,
            };
        }

        constexpr char8_t ascii_lower(const char8_t value) noexcept
        {
            if (value >= u8'A' && value <= u8'Z')
                return static_cast<char8_t>(value - u8'A' + u8'a');
            return value;
        }

        class posix_project_path_resolver final : public project_path_resolver
        {
        public:
            [[nodiscard]] project_path_resolution resolve(const std::u8string_view original_path, const std::u8string_view document_path) noexcept override
            {
                return resolve_project_path(original_path, document_path);
            }

            [[nodiscard]] bool normalized_equal(const std::u8string_view left, const std::u8string_view right) noexcept override
            {
                return normalized_project_paths_equal(left, right);
            }
        };
    } // namespace

    configured_path_state project_path_state_from_error(const std::uint32_t native_error) noexcept
    {
        switch (native_error)
        {
        case ENOENT:
        case ENOTDIR:
            return configured_path_state::missing;
        case EINVAL:
        case ENAMETOOLONG:
        case EILSEQ:
            return configured_path_state::invalid;
        default:
            return configured_path_state::inaccessible;
        }
    }

    std::u8string absolute_workspace_document_path(const std::u8string_view path) noexcept
    {
        try
        {
            if (path.empty() || path.find(char8_t {}) != std::u8string_view::npos)
                return std::u8string { path };
            if (path.front() == u8'/')
                return normalize_absolute(path);
            std::u8string base { current_directory() };
            if (base.empty())
                return std::u8string { path };
            base.push_back(u8'/');
            base.append(path);
            return normalize_absolute(base);
        }
        catch (...)
        {
            return std::u8string { path };
        }
    }

    project_path_resolution resolve_project_path(const std::u8string_view original_path, const std::u8string_view document_path) noexcept
    {
        try
        {
            return resolve_project_path_impl(original_path, document_path);
        }
        catch (...)
        {
            return invalid_resolution(static_cast<std::uint32_t>(ENOMEM));
        }
    }

    bool normalized_project_paths_equal(const std::u8string_view left, const std::u8string_view right) noexcept
    {
        // macOS의 기본 볼륨(APFS)은 대소문자를 가리지 않는다. Win32 판(`CompareStringOrdinal`의 대소문자 무시)과 같이
        // ASCII 대소문자를 접어 같은 저장소의 중복 등록을 막는다.
        if (left.size() != right.size())
            return false;
        for (std::size_t index = 0; index < left.size(); ++index)
            if (ascii_lower(left[index]) != ascii_lower(right[index]))
                return false;
        return true;
    }

    std::unique_ptr<project_path_resolver> make_project_path_resolver()
    {
        return std::make_unique<posix_project_path_resolver>();
    }
} // namespace gitman::win32
