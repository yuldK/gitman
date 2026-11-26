#include "domain/function_button.h"
#include "domain/project.h"
#include "infrastructure/function_execution_policy.h"
#include "platform/win32/win32_process_launcher.h"

#include "helpers/platform_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

// 운영 launcher는 `CREATE_NO_WINDOW`를 주지 않으므로 (설계 4.1), 이 파일의 test가 띄우는
// 콘솔 자식은 gitman_tests를 콘솔 없이 돌릴 때(IDE test explorer 등) 콘솔 창을 잠깐 띄울
// 수 있다. 콘솔에서 돌리면 그 콘솔을 함께 쓴다. test를 위해 운영 플래그를 바꾸지 않는다.

namespace {
    using gitman::test::scoped_environment_variable;
    using gitman::test::test_child_path;

    class temporary_directory_fixture
    {
    public:
        temporary_directory_fixture()
        {
            std::error_code error {};
            const std::filesystem::path base { std::filesystem::temp_directory_path(error) };
            REQUIRE_FALSE(static_cast<bool>(error));

            const auto token { std::chrono::steady_clock::now().time_since_epoch().count() };
            for (std::size_t attempt = 0; attempt < 100; ++attempt)
            {
                error.clear();
                // 공백과 한글이 든 작업 폴더도 그대로 넘어가는지 함께 본다.
                const std::filesystem::path candidate {
                    base / (u8"gitman 분리 실행 test-" + gitman::test::decimal(static_cast<std::uint64_t>(token)) + u8"-" + gitman::test::decimal(attempt)),
                };
                if (std::filesystem::create_directory(candidate, error))
                {
                    // 자식이 보고하는 작업 폴더(`getcwd`)는 링크를 푼 경로다 (macOS의 `/var` → `/private/var`).
                    #if defined(_WIN32)
                    root_ = candidate;
#else
                    root_ = std::filesystem::canonical(candidate);
#endif
                    break;
                }
            }
            REQUIRE_FALSE(root_.empty());
        }

        ~temporary_directory_fixture()
        {
            std::error_code error {};
            std::filesystem::remove_all(root_, error);
        }

        temporary_directory_fixture(const temporary_directory_fixture&) = delete;
        temporary_directory_fixture(temporary_directory_fixture&&) = delete;
        temporary_directory_fixture& operator=(const temporary_directory_fixture&) = delete;
        temporary_directory_fixture& operator=(temporary_directory_fixture&&) = delete;

        [[nodiscard]] const std::filesystem::path& root() const noexcept
        {
            return root_;
        }

    private:
        std::filesystem::path root_ {};
    };

    // 분리 실행은 기다리지 않으므로 자식이 남긴 보고 파일을 일정 시간 기다린다.
    std::optional<std::string> wait_for_report(const std::filesystem::path& path)
    {
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 10 } };
        while (std::chrono::steady_clock::now() < deadline)
        {
            std::error_code error {};
            if (std::filesystem::exists(path, error))
            {
                std::ifstream stream { path, std::ios::binary };
                return std::string { std::istreambuf_iterator<char> { stream }, std::istreambuf_iterator<char> {} };
            }
            std::this_thread::sleep_for(std::chrono::milliseconds { 20 });
        }
        return std::nullopt;
    }

    std::string as_bytes(const std::u8string_view text)
    {
        return std::string { text.begin(), text.end() };
    }
} // namespace

TEST_CASE("A detached launch runs the absolute program with its cwd and GITMAN environment", "[function_buttons][t4]")
{
    const temporary_directory_fixture directory {};
    const std::filesystem::path working_directory { directory.root() / u8"작업 폴더" };
    REQUIRE(std::filesystem::create_directory(working_directory));
    const std::filesystem::path report { directory.root() / u8"report.txt" };

    gitman::project_definition project {};
    project.id = { u8"frontend" };
    project.path.original = u8"frontend";
    project.path.normalized = working_directory.u8string();
    project.display_name = u8"Frontend Web";
#if defined(_WIN32)
    constexpr std::u8string_view document_path { u8"E:/repos/team.version-list" };
    constexpr std::string_view workspace_folder { "E:\\repos" };
#else
    constexpr std::u8string_view document_path { u8"/repos/team.version-list" };
    constexpr std::string_view workspace_folder { "/repos" };
#endif
    const std::vector<gitman::variable_binding> builtins { gitman::make_builtin_variables(document_path, project, nullptr) };

    // 조회 전이라 `GITMAN_BRANCH`는 내보내지 않는다. 부모가 물려준 낡은 값도 자식에게 가지 않아야 한다.
    const scoped_environment_variable stale_branch { u8"GITMAN_BRANCH", u8"stale" };
    const scoped_environment_variable no_prompt { u8"GIT_TERMINAL_PROMPT", std::nullopt };

    gitman::function_command command {};
    command.program = test_child_path();
    command.arguments = {
        u8"write-report",
        report.u8string(),
        u8"GITMAN_PROJECT_ID",
        u8"GITMAN_PROJECT_ROOT",
        u8"GITMAN_PROJECT_NAME",
        u8"GITMAN_WORKSPACE_FOLDER",
        u8"GITMAN_BRANCH",
        u8"GIT_TERMINAL_PROMPT",
    };
    command.working_directory = working_directory.u8string();

    const std::unique_ptr<gitman::process_launcher> launcher { gitman::win32::make_process_launcher() };
    const gitman::process_launch_result result { launcher->launch(gitman::make_function_launch_request(command, builtins)) };
    REQUIRE(result.started());
    REQUIRE(result.diagnostics.empty());

    const std::optional<std::string> written { wait_for_report(report) };
    REQUIRE(written.has_value());
    const std::string expected {
        "cwd=" + as_bytes(working_directory.u8string()) + "\n"
        + "GITMAN_PROJECT_ID=frontend\n"
        + "GITMAN_PROJECT_ROOT=" + as_bytes(working_directory.u8string()) + "\n"
        + "GITMAN_PROJECT_NAME=Frontend Web\n"
        + "GITMAN_WORKSPACE_FOLDER=" + std::string { workspace_folder } + "\n"
        + "GITMAN_BRANCH=<unset>\n"
        + "GIT_TERMINAL_PROMPT=<unset>\n"
    };
    REQUIRE(*written == expected);
}

TEST_CASE("A detached launch returns without waiting for the child", "[function_buttons][t4]")
{
    // 자식이 test보다 오래 살므로 지울 임시 폴더를 작업 폴더로 잡지 않는다. 작업 폴더로 쓰는
    // 동안에는 그 폴더를 지울 수 없다.
    gitman::process_launch_request request {};
    request.executable = test_child_path();
    // 자식은 10초를 자고, 판정은 2초 안에 돌아왔는지만 본다. `CreateProcessW`가 느린
    // 기계에서도 거짓 실패하지 않도록 둘 사이를 넉넉히 벌린다.
    request.arguments = { u8"hold-handles", u8"10000" };
    request.working_directory = gitman::test::system_directory();

    const std::unique_ptr<gitman::process_launcher> launcher { gitman::win32::make_process_launcher() };
    const auto started { std::chrono::steady_clock::now() };
    const gitman::process_launch_result result { launcher->launch(request) };
    const auto elapsed { std::chrono::steady_clock::now() - started };
    REQUIRE(result.started());
    REQUIRE(elapsed < std::chrono::milliseconds { 2000 });
}

TEST_CASE("A detached launch does not infer a missing extension", "[function_buttons][t4]")
{
    const temporary_directory_fixture directory {};
    std::u8string executable { test_child_path() };
#if defined(_WIN32)
    REQUIRE(executable.ends_with(u8".exe"));
    executable.resize(executable.size() - 4);
#else
    // POSIX에는 확장자 추론이 없다. 없는 이름이 그대로 실패하는지만 본다.
    executable += u8"-missing";
#endif

    gitman::process_launch_request request {};
    request.executable = executable;
    request.arguments = { u8"exit", u8"0" };
    request.working_directory = directory.root().u8string();

    const std::unique_ptr<gitman::process_launcher> launcher { gitman::win32::make_process_launcher() };
    const gitman::process_launch_result result { launcher->launch(request) };
    REQUIRE(result.status == gitman::process_launch_status::start_failed);
    REQUIRE(result.native_error == std::optional<std::uint32_t> { gitman::test::file_not_found_error });
    REQUIRE(result.diagnostics.size() == 1u);
    REQUIRE(result.diagnostics.front().code == gitman::diagnostic_code::process_start_failed);
}

TEST_CASE("A detached launch rejects relative paths before starting", "[function_buttons][t4]")
{
    const std::unique_ptr<gitman::process_launcher> launcher { gitman::win32::make_process_launcher() };

    gitman::process_launch_request relative_program {};
    relative_program.executable = u8"gitman_process_test_child" + std::u8string { gitman::test::executable_suffix };
    relative_program.working_directory = gitman::test::system_directory();
    const gitman::process_launch_result program_result { launcher->launch(relative_program) };
    REQUIRE(program_result.status == gitman::process_launch_status::invalid_request);
    REQUIRE(program_result.diagnostics.front().code == gitman::diagnostic_code::invalid_process_request);

    gitman::process_launch_request relative_directory {};
    relative_directory.executable = test_child_path();
    relative_directory.working_directory = u8"tools";
    const gitman::process_launch_result directory_result { launcher->launch(relative_directory) };
    REQUIRE(directory_result.status == gitman::process_launch_status::invalid_request);
}

TEST_CASE("A detached launch reports a missing working directory as a start failure", "[function_buttons][t4]")
{
    const temporary_directory_fixture directory {};
    gitman::process_launch_request request {};
    request.executable = test_child_path();
    request.arguments = { u8"exit", u8"0" };
    request.working_directory = (directory.root() / u8"없는 폴더").u8string();

    const std::unique_ptr<gitman::process_launcher> launcher { gitman::win32::make_process_launcher() };
    const gitman::process_launch_result result { launcher->launch(request) };
    REQUIRE(result.status == gitman::process_launch_status::start_failed);
    REQUIRE(result.native_error.has_value());
}
