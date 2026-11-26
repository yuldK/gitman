// macOS 어댑터의 계약 test다. Windows 판의 같은 계약은 project_path_tests·win32_text_transcoder_tests·file_association_tests·
// cmd_target_inspector_tests가 본다 (ADR-009). 여기서는 POSIX 규칙이 그 계약을 어떻게 채우는지만 본다.
#include "application/process_cancellation.h"
#include "domain/app_settings.h"
#include "domain/function_button.h"
#include "domain/path_syntax.h"
#include "infrastructure/command_line_builder.h"
#include "platform/win32/project_file_system.h"
#include "platform/win32/win32_app_settings_path.h"
#include "platform/win32/win32_cmd_target_inspector.h"
#include "platform/win32/win32_directory_enumerator.h"
#include "platform/win32/win32_file_association.h"
#include "platform/win32/win32_text_transcoder.h"
#include "platform/win32/win32_vcs_file_probe.h"

#include "helpers/platform_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
    class temporary_directory_fixture
    {
    public:
        temporary_directory_fixture()
        {
            const auto token { std::chrono::steady_clock::now().time_since_epoch().count() };
            const std::filesystem::path candidate { std::filesystem::temp_directory_path() / (u8"gitman macOS test-" + gitman::test::decimal(static_cast<std::uint64_t>(token))) };
            REQUIRE(std::filesystem::create_directory(candidate));
            root_ = std::filesystem::canonical(candidate);
        }

        ~temporary_directory_fixture()
        {
            std::error_code error {};
            std::filesystem::remove_all(root_, error);
        }

        temporary_directory_fixture(const temporary_directory_fixture&) = delete;
        temporary_directory_fixture& operator=(const temporary_directory_fixture&) = delete;

        [[nodiscard]] const std::filesystem::path& root() const noexcept
        {
            return root_;
        }

    private:
        std::filesystem::path root_ {};
    };
} // namespace

TEST_CASE("POSIX paths are absolute only from the root and use one separator", "[macos][path]")
{
    REQUIRE(gitman::is_absolute_path(u8"/Users/me/repo"));
    REQUIRE_FALSE(gitman::is_absolute_path(u8"repo"));
    REQUIRE_FALSE(gitman::is_absolute_path(u8"C:/work/repo"));
    REQUIRE_FALSE(gitman::is_absolute_path(u8""));

    REQUIRE(gitman::parent_directory(u8"/Users/me/team.version-list") == u8"/Users/me");
    REQUIRE(gitman::parent_directory(u8"/team.version-list") == u8"/");
    REQUIRE(gitman::parent_directory(u8"team.version-list").empty());

    REQUIRE(gitman::relative_path(u8"/work/repos/alpha", u8"/work/docs") == u8"../repos/alpha");
    REQUIRE(gitman::relative_path(u8"/work/docs", u8"/work/docs") == u8".");
    // 대소문자가 다르면 다른 구성 요소다.
    REQUIRE(gitman::relative_path(u8"/Work/a", u8"/work") == u8"../Work/a");

    REQUIRE(gitman::join_native_path(u8"/work", u8"a") == u8"/work/a");
    REQUIRE(gitman::join_native_path(u8"/work/", u8"a") == u8"/work/a");
    // `\`는 이름의 글자라 표시에서도 바뀌지 않는다.
    REQUIRE(gitman::to_display_path(u8"/work/a\\b") == u8"/work/a\\b");
}

TEST_CASE("macOS project paths resolve lexically against the document folder", "[macos][path]")
{
    const temporary_directory_fixture directory {};
    const std::filesystem::path repository { directory.root() / u8"저장소 a" };
    REQUIRE(std::filesystem::create_directory(repository));
    {
        std::ofstream file { directory.root() / u8"file.txt" };
        file << "x";
    }
    const std::u8string document { (directory.root() / u8"docs" / u8"team.version-list").u8string() };
    REQUIRE(std::filesystem::create_directory(directory.root() / u8"docs"));

    const gitman::project_path_resolution relative { gitman::win32::resolve_project_path(u8"../저장소 a/", document) };
    REQUIRE(relative.state == gitman::configured_path_state::available);
    REQUIRE(relative.normalized == repository.u8string());

    // Windows에서 지은 문서의 상대 경로(`\` 구분)도 같은 자리로 풀린다.
    const gitman::project_path_resolution windows_style { gitman::win32::resolve_project_path(u8"..\\저장소 a", document) };
    REQUIRE(windows_style.normalized == repository.u8string());
    REQUIRE(windows_style.state == gitman::configured_path_state::available);

    const gitman::project_path_resolution absolute { gitman::win32::resolve_project_path(repository.u8string() + u8"/./", document) };
    REQUIRE(absolute.normalized == repository.u8string());

    REQUIRE(gitman::win32::resolve_project_path(u8"../file.txt", document).state == gitman::configured_path_state::not_directory);
    const gitman::project_path_resolution missing { gitman::win32::resolve_project_path(u8"../없음", document) };
    REQUIRE(missing.state == gitman::configured_path_state::missing);
    REQUIRE(missing.native_error.has_value());
    REQUIRE(gitman::win32::resolve_project_path(u8"", document).state == gitman::configured_path_state::invalid);

    // 같은 저장소의 대소문자만 다른 경로는 중복이다 (APFS 기본 볼륨은 대소문자를 가리지 않는다).
    REQUIRE(gitman::win32::normalized_project_paths_equal(u8"/Work/Repo", u8"/work/repo"));
    REQUIRE_FALSE(gitman::win32::normalized_project_paths_equal(u8"/work/repo", u8"/work/repo2"));
}

TEST_CASE("macOS command line document paths become absolute from the current folder", "[macos][path][options]")
{
    const temporary_directory_fixture directory {};
    const std::filesystem::path previous { std::filesystem::current_path() };
    std::filesystem::current_path(directory.root());
    const std::u8string absolute { gitman::win32::absolute_workspace_document_path(u8"./docs/../team.version-list") };
    std::filesystem::current_path(previous);
    REQUIRE(absolute == (directory.root() / u8"team.version-list").u8string());
    REQUIRE(gitman::win32::absolute_workspace_document_path(u8"/a/b/../c.version-list") == u8"/a/c.version-list");
}

TEST_CASE("macOS directory listing marks symbolic links like junctions", "[macos][discovery]")
{
    const temporary_directory_fixture directory {};
    REQUIRE(std::filesystem::create_directory(directory.root() / u8"real"));
    std::filesystem::create_directory_symlink(directory.root() / u8"real", directory.root() / u8"link");
    {
        std::ofstream file { directory.root() / u8"file.txt" };
        file << "x";
    }

    gitman::directory_listing listing { gitman::win32::enumerate_directory(directory.root().u8string()) };
    REQUIRE(listing.succeeded);
    std::ranges::sort(listing.entries, {}, &gitman::directory_entry::name);
    REQUIRE(listing.entries.size() == 3);
    REQUIRE(listing.entries[0].name == u8"file.txt");
    REQUIRE_FALSE(listing.entries[0].is_directory);
    REQUIRE(listing.entries[1].name == u8"link");
    REQUIRE(listing.entries[1].is_reparse_point);
    // 폴더를 가리키는 링크는 Windows의 junction처럼 폴더이기도 하다. 탐색이 reparse point로 판정해 까닭을 남긴다.
    REQUIRE(listing.entries[1].is_directory);
    REQUIRE(listing.entries[2].name == u8"real");
    REQUIRE(listing.entries[2].is_directory);

    REQUIRE_FALSE(gitman::win32::enumerate_directory(u8"relative").succeeded);
    const gitman::directory_listing missing { gitman::win32::enumerate_directory((directory.root() / u8"none").u8string()) };
    REQUIRE_FALSE(missing.succeeded);
    REQUIRE(missing.native_error.has_value());
}

TEST_CASE("macOS VCS probes read prefixes and tool locations", "[macos][vcs]")
{
    const temporary_directory_fixture directory {};
    const std::filesystem::path file { directory.root() / u8"HEAD" };
    {
        std::ofstream stream { file, std::ios::binary };
        stream << "0123456789";
    }
    REQUIRE(gitman::win32::probe_vcs_path(file.u8string()) == gitman::vcs_path_kind::file);
    REQUIRE(gitman::win32::probe_vcs_path(directory.root().u8string()) == gitman::vcs_path_kind::directory);
    REQUIRE(gitman::win32::probe_vcs_path((directory.root() / u8"none").u8string()) == gitman::vcs_path_kind::missing);

    const gitman::vcs_file_content whole { gitman::win32::read_vcs_file_prefix(file.u8string(), 64) };
    REQUIRE(whole.kind == gitman::vcs_path_kind::file);
    REQUIRE(whole.bytes == u8"0123456789");
    REQUIRE_FALSE(whole.truncated);
    const gitman::vcs_file_content prefix { gitman::win32::read_vcs_file_prefix(file.u8string(), 4) };
    REQUIRE(prefix.bytes == u8"0123");
    REQUIRE(prefix.truncated);

    // Finder에서 띄운 앱의 짧은 `PATH`에 없는 패키지 관리자 자리를 마지막에 본다.
    const gitman::vcs_tool_environment environment { gitman::win32::current_vcs_tool_environment() };
    REQUIRE(std::ranges::find(environment.program_files_directories, std::u8string { u8"/opt/homebrew" }) != environment.program_files_directories.end());
    const std::vector<gitman::vcs_tool_candidate> candidates { gitman::vcs_tool_candidates(gitman::repository_kind::git, {}, { u8"/usr/bin:relative:/usr/bin/", { u8"/opt/homebrew" } }) };
    REQUIRE(candidates.size() == 2);
    REQUIRE(candidates[0].executable == u8"/usr/bin/git");
    REQUIRE(candidates[1].executable == u8"/opt/homebrew/bin/git");
}

TEST_CASE("macOS keeps app settings in Application Support", "[macos][settings]")
{
    const std::u8string path { gitman::win32::app_settings_file_path() };
    REQUIRE(path.ends_with(u8"/Library/Application Support/gitman/" + std::u8string { gitman::app_settings_file_name }));
}

TEST_CASE("macOS has no code page transcoding and no cmd target inspection", "[macos][process]")
{
    const std::unique_ptr<gitman::text_transcoder> transcoder { gitman::win32::make_active_code_page_transcoder() };
    REQUIRE_FALSE(transcoder->to_utf8(u8"\xC7\xD1").has_value());

    REQUIRE_FALSE(gitman::is_cmd_program(u8"/bin/cmd.exe"));
    REQUIRE(gitman::function_command_line_syntax(u8"/bin/cmd.exe") == gitman::command_line_syntax::argv);
    // POSIX에는 실행을 가로채는 확장자 규칙이 없다. 절대 경로만 본다.
    REQUIRE_FALSE(gitman::check_function_program(u8"/usr/local/bin/build.sh").has_value());
    REQUIRE(gitman::check_function_program(u8"build.sh") == gitman::function_program_rejection::not_absolute);

    const std::unique_ptr<gitman::cmd_target_inspector> inspector { gitman::win32::make_cmd_target_inspector() };
    const gitman::process_cancellation_token token {};
    REQUIRE(inspector->inspect({}, token).outcome == gitman::cmd_inspection_outcome::failed);
    const std::vector<std::u8string> arguments { u8"gitman", u8"--anything" };
    REQUIRE_FALSE(gitman::win32::run_cmd_target_probe(arguments).has_value());
}

TEST_CASE("The recorded command line uses POSIX shell quoting", "[macos][process]")
{
    const std::vector<std::u8string> arguments { u8"status", u8"with space", u8"it's", u8"" };
    REQUIRE(gitman::build_process_command_line(u8"/usr/bin/git", arguments, gitman::command_line_syntax::argv) == u8"/usr/bin/git status 'with space' 'it'\\''s' ''");
}

TEST_CASE("File association needs the app bundle on macOS", "[macos][shell]")
{
    // test 실행 파일은 번들 밖이다. 등록은 까닭을 담아 실패하고 아무것도 바꾸지 않는다.
    const gitman::win32::file_association_outcome outcome { gitman::win32::register_file_association(gitman::test::current_test_executable().u8string()) };
    REQUIRE_FALSE(outcome.succeeded);
    REQUIRE(outcome.diagnostics.size() == 1);
    REQUIRE_FALSE(gitman::win32::file_association_registered(gitman::test::current_test_executable().u8string()));
    REQUIRE(gitman::win32::current_executable_path() == gitman::test::current_test_executable().u8string());
}
