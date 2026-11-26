#include "platform/win32/workspace_document_file_system.h"

#include "platform/macos/posix_file.h"

#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

// `platform/win32/workspace_document_file_system.h`의 macOS 구현이다. 같은 폴더의 임시 파일에 쓰고 `F_FULLFSYNC`로 기기까지
// 내린 뒤 이름을 바꿔 교체한다 (Win32의 `FlushFileBuffers` + `MoveFileExW(WRITE_THROUGH)` 자리). 덮어쓰지 말라는 요청은
// `renamex_np(RENAME_EXCL)`로 지킨다. backup 파일은 남기지 않는다.
namespace gitman::win32 {
    namespace {
        std::atomic_uint64_t temporary_file_sequence { 0 };

        bool valid_path(const std::string& path) noexcept
        {
            return path.empty() == false && path.front() == '/' && path.find('\0') == std::string::npos;
        }

        std::uint32_t errno_or(const int fallback) noexcept
        {
            return static_cast<std::uint32_t>(errno != 0 ? errno : fallback);
        }

        workspace_file_read_result read_impl(const std::u8string_view path)
        {
            const std::string text { macos::to_narrow(path) };
            if (valid_path(text) == false)
                return { workspace_file_read_state::failed, {}, static_cast<std::uint32_t>(EINVAL) };
            macos::whole_file_read read { macos::read_whole_file(path, std::numeric_limits<std::size_t>::max()) };
            if (read.bytes.has_value() == false)
            {
                if (read.missing)
                    return { workspace_file_read_state::not_found, {}, static_cast<std::uint32_t>(read.error) };
                return { workspace_file_read_state::failed, {}, static_cast<std::uint32_t>(read.error != 0 ? read.error : EIO) };
            }
            return { workspace_file_read_state::available, macos::to_u8(*read.bytes), std::nullopt };
        }

        struct temporary_file
        {
            macos::unique_fd file {};
            std::string path {};
            std::uint32_t native_error { 0 };
        };

        temporary_file create_temporary_file(const std::string& document_path)
        {
            const std::size_t slash { document_path.find_last_of('/') };
            const std::string directory { document_path.substr(0, slash + 1) };
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                const std::uint64_t sequence { temporary_file_sequence.fetch_add(1, std::memory_order_relaxed) };
                std::string path { directory + ".gitman-" + std::to_string(::getpid()) + "-" + std::to_string(sequence) + ".tmp" };
                macos::unique_fd file { ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644) };
                if (file.valid())
                    return { std::move(file), std::move(path), 0 };
                if (errno != EEXIST)
                    return { {}, {}, errno_or(EIO) };
            }
            return { {}, {}, static_cast<std::uint32_t>(EEXIST) };
        }

        workspace_file_commit_result atomic_commit_impl(const std::u8string_view document_path, const std::u8string_view bytes, const bool replace_existing)
        {
            const std::string target { macos::to_narrow(document_path) };
            if (valid_path(target) == false)
                return { workspace_file_commit_failure::write, static_cast<std::uint32_t>(EINVAL) };

            temporary_file temporary { create_temporary_file(target) };
            if (temporary.file.valid() == false)
                return { workspace_file_commit_failure::write, temporary.native_error };

            if (macos::write_all(temporary.file.get(), bytes.data(), bytes.size()) == false)
            {
                const std::uint32_t error { errno_or(EIO) };
                temporary.file.reset();
                static_cast<void>(::unlink(temporary.path.c_str()));
                return { workspace_file_commit_failure::write, error };
            }
            // `fsync`는 기기의 쓰기 캐시까지 내리지 않는다. 지원하지 않는 파일 시스템(일부 네트워크 볼륨)이면 `fsync`로 물러선다.
            if (::fcntl(temporary.file.get(), F_FULLFSYNC) != 0 && ::fsync(temporary.file.get()) != 0)
            {
                const std::uint32_t error { errno_or(EIO) };
                temporary.file.reset();
                static_cast<void>(::unlink(temporary.path.c_str()));
                return { workspace_file_commit_failure::flush, error };
            }
            temporary.file.reset();

            const int renamed { replace_existing ? ::rename(temporary.path.c_str(), target.c_str()) : ::renamex_np(temporary.path.c_str(), target.c_str(), RENAME_EXCL) };
            if (renamed == 0)
                return {};
            const std::uint32_t error { errno_or(EIO) };
            static_cast<void>(::unlink(temporary.path.c_str()));
            return { workspace_file_commit_failure::replace, error };
        }
    } // namespace

    workspace_file_read_result workspace_document_file_system::read(const std::u8string_view path) noexcept
    {
        try
        {
            return read_impl(path);
        }
        catch (...)
        {
            return { workspace_file_read_state::failed, {}, static_cast<std::uint32_t>(ENOMEM) };
        }
    }

    workspace_file_commit_result workspace_document_file_system::atomic_commit(const std::u8string_view document_path, const std::u8string_view bytes, const bool replace_existing) noexcept
    {
        try
        {
            return atomic_commit_impl(document_path, bytes, replace_existing);
        }
        catch (...)
        {
            return { workspace_file_commit_failure::write, static_cast<std::uint32_t>(ENOMEM) };
        }
    }
} // namespace gitman::win32
