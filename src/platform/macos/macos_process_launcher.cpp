#include "platform/win32/win32_process_launcher.h"

#include "platform/macos/posix_file.h"
#include "platform/macos/posix_process.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// `platform/win32/win32_process_launcher.h`의 macOS 구현이다. 기능 버튼의 분리 실행(function-buttons-design 4.2)이다.
//  - 자식은 새 세션의 우두머리다 (`POSIX_SPAWN_SETSID`). 앱이 끝나도, 앱의 프로세스 그룹에 보낸 신호를 받아도 함께 끝나지 않는다.
//  - 기술자는 넘기지 않는다 (`POSIX_SPAWN_CLOEXEC_DEFAULT`). 표준 입출력은 `/dev/null`이다. Windows 판은 콘솔 프로그램에 자기
//    콘솔 창을 주지만 macOS에는 그 자리가 없다 — 터미널이 필요한 도구는 `/usr/bin/open -a Terminal <스크립트>`처럼 적는다.
//  - 기다리지 않는다. 다만 끝난 자식이 좀비로 남지 않게 떼어 둔 thread 하나가 거둔다. 앱이 먼저 끝나면 launchd가 거둔다.
namespace gitman::win32 {
    namespace {
        process_launch_result make_start_failure(const std::u8string_view message, const std::uint32_t native_error)
        {
            process_launch_result result {};
            result.status = process_launch_status::start_failed;
            result.native_error = native_error;
            diagnostic value {};
            value.code = diagnostic_code::process_start_failed;
            value.severity = diagnostic_severity::error;
            value.message = std::u8string { message };
            value.native_error = native_error;
            result.diagnostics.push_back(std::move(value));
            return result;
        }

        // 예외로 빠진 경로도 `start_failed`에 `process_start_failed` 진단을 붙인다는 계약을 지킨다.
        process_launch_result make_unexpected_failure_result() noexcept
        {
            process_launch_result result {};
            result.status = process_launch_status::start_failed;
            result.native_error = static_cast<std::uint32_t>(ENOMEM);
            try
            {
                diagnostic value {};
                value.code = diagnostic_code::process_start_failed;
                value.severity = diagnostic_severity::error;
                value.message = u8"프로세스 실행 중 예기치 않은 오류가 발생했습니다.";
                value.native_error = result.native_error;
                result.diagnostics.push_back(std::move(value));
            }
            catch (...)
            {
                // 진단 문자열조차 만들 수 없는 상황이다.
            }
            return result;
        }

        process_launch_result launch_impl(const process_launch_request& request)
        {
            std::vector<diagnostic> validation { validate_process_launch_request(request) };
            if (validation.empty() == false)
            {
                process_launch_result result {};
                result.status = process_launch_status::invalid_request;
                result.diagnostics = std::move(validation);
                return result;
            }

            macos::spawn_arguments arguments { macos::make_spawn_arguments(request.executable, request.arguments, request.environment_overrides) };
            const std::string working_directory { macos::to_narrow(request.working_directory) };

            posix_spawn_file_actions_t actions {};
            posix_spawnattr_t attributes {};
            if (::posix_spawn_file_actions_init(&actions) != 0)
                return make_start_failure(u8"프로그램 시작을 준비하지 못했습니다.", static_cast<std::uint32_t>(ENOMEM));
            if (::posix_spawnattr_init(&attributes) != 0)
            {
                static_cast<void>(::posix_spawn_file_actions_destroy(&actions));
                return make_start_failure(u8"프로그램 시작을 준비하지 못했습니다.", static_cast<std::uint32_t>(ENOMEM));
            }

            bool prepared { ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) == 0 };
            sigset_t defaults {};
            sigemptyset(&defaults);
            sigaddset(&defaults, SIGPIPE);
            sigaddset(&defaults, SIGINT);
            sigaddset(&defaults, SIGTERM);
            sigaddset(&defaults, SIGCHLD);
            sigset_t empty_mask {};
            sigemptyset(&empty_mask);
            prepared = prepared && ::posix_spawnattr_setsigdefault(&attributes, &defaults) == 0;
            prepared = prepared && ::posix_spawnattr_setsigmask(&attributes, &empty_mask) == 0;
            prepared = prepared && ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0) == 0;
            prepared = prepared && ::posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0) == 0;
            prepared = prepared && ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) == 0;
            prepared = prepared && ::posix_spawn_file_actions_addchdir_np(&actions, working_directory.c_str()) == 0;

            pid_t child { -1 };
            int spawned { EINVAL };
            if (prepared)
                spawned = ::posix_spawn(&child, arguments.argument_storage.front().c_str(), &actions, &attributes, arguments.argv.data(), arguments.envp.data());
            static_cast<void>(::posix_spawn_file_actions_destroy(&actions));
            static_cast<void>(::posix_spawnattr_destroy(&attributes));
            if (prepared == false)
                return make_start_failure(u8"프로그램 시작을 준비하지 못했습니다.", static_cast<std::uint32_t>(EINVAL));
            if (spawned != 0)
                return make_start_failure(u8"프로그램을 시작하지 못했습니다.", static_cast<std::uint32_t>(spawned));

            // 거두는 thread를 만들지 못하면 자식은 앱이 끝날 때까지 좀비로 남을 뿐 실행에는 지장이 없다.
            try
            {
                const auto reap = [child]() {
                    int status { 0 };
                    while (::waitpid(child, &status, 0) < 0 && errno == EINTR)
                    {
                    }
                };
                std::thread { reap }.detach();
            }
            catch (...)
            {
            }

            process_launch_result result {};
            result.status = process_launch_status::started;
            return result;
        }

        class posix_process_launcher final : public process_launcher
        {
        public:
            [[nodiscard]] process_launch_result launch(const process_launch_request& request) noexcept override
            {
                try
                {
                    return launch_impl(request);
                }
                catch (...)
                {
                    return make_unexpected_failure_result();
                }
            }
        };
    } // namespace

    std::unique_ptr<process_launcher> make_process_launcher()
    {
        return std::make_unique<posix_process_launcher>();
    }
} // namespace gitman::win32
