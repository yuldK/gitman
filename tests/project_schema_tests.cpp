#include "infrastructure/json_workspace_document.h"

#include "helpers/platform_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#ifndef GITMAN_TEST_FIXTURE_DIRECTORY
#error GITMAN_TEST_FIXTURE_DIRECTORY must identify the schema fixture directory.
#endif

namespace {
    const std::u8string test_document_path { gitman::test::native_path(u8"E:/work/example.version-list") };

    bool u8_equal(const std::u8string_view left, const std::u8string_view right) noexcept
    {
        return left == right;
    }

    std::u8string load_fixture(const std::string_view file_name)
    {
        const std::filesystem::path fixture_path { std::filesystem::path { GITMAN_TEST_FIXTURE_DIRECTORY } / std::string { file_name } };
        std::ifstream stream { fixture_path, std::ios::binary };
        REQUIRE(stream.is_open());
        const std::string bytes { std::istreambuf_iterator<char> { stream }, std::istreambuf_iterator<char> {} };
        REQUIRE_FALSE(stream.bad());
        return {
            reinterpret_cast<const char8_t*>(bytes.data()),
            bytes.size(),
        };
    }

    const gitman::diagnostic* find_diagnostic(const gitman::workspace_document_parse_result& result, const gitman::diagnostic_code code, const std::u8string_view json_pointer) noexcept
    {
        for (const auto& diagnostic : result.diagnostics)
            if (diagnostic.code == code && diagnostic.source.json_pointer == json_pointer)
                return &diagnostic;
        return nullptr;
    }

    // fixture 원문의 `from`을 모두 `to`로 바꾼다. Windows 꼴로 적힌 fixture 경로를 이 OS의 꼴로 옮길 때 쓴다.
    [[maybe_unused]] void replace_text(std::u8string& text, const std::u8string_view from, const std::u8string_view to)
    {
        for (std::size_t position { text.find(from) }; position != std::u8string::npos; position = text.find(from, position + to.size()))
            text.replace(position, from.size(), to);
    }

    std::u8string document_with_project(const std::u8string_view project_json)
    {
        std::u8string source { u8"{\"schema_version\":1,\"projects\":[" };
        source.append(project_json);
        source.append(u8"]}");
        return source;
    }

    struct document_error_case
    {
        std::u8string_view source {};
        gitman::diagnostic_code code { gitman::diagnostic_code::unknown };
        std::u8string_view json_pointer {};
    };

    struct project_error_case
    {
        std::u8string_view project_json {};
        gitman::diagnostic_code code { gitman::diagnostic_code::unknown };
        std::u8string_view json_pointer {};
    };
} // namespace

TEST_CASE("Schema parser loads complete and defaulted projects", "[workspace][schema]")
{
    const std::u8string source { load_fixture("valid-complete.version-list") };
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };

    REQUIRE(result.document.has_value());
    REQUIRE_FALSE(result.has_errors());
    REQUIRE_FALSE(result.has_warnings());
    REQUIRE(result.diagnostics.empty());
    REQUIRE(u8_equal(result.shadow.source_json, source));

    const gitman::workspace_document& document { *result.document };
    REQUIRE(document.schema_version == 1);
    REQUIRE(u8_equal(document.document_path, test_document_path));
    REQUIRE(document.projects.size() == 2);

    const gitman::project_definition& alpha { document.projects[0] };
    REQUIRE(u8_equal(alpha.id.value, u8"alpha"));
    REQUIRE(u8_equal(alpha.path.original, u8"D:/작업/alpha"));
    REQUIRE(alpha.path.normalized.empty());
    REQUIRE(alpha.path.state == gitman::configured_path_state::unchecked);
    REQUIRE(u8_equal(alpha.display_name, u8"알파 😀"));
    REQUIRE(alpha.hint == gitman::vcs_hint::git);
    REQUIRE_FALSE(alpha.enabled);
    REQUIRE(alpha.preferred_remote.has_value());
    REQUIRE(u8_equal(*alpha.preferred_remote, u8"upstream"));
    REQUIRE(alpha.svn_switch_targets.size() == 2);
    REQUIRE(u8_equal(alpha.svn_switch_targets[0], u8"https://svn.example.test/project/trunk"));
    REQUIRE(u8_equal(alpha.svn_switch_targets[1], u8"https://svn.example.test/project/branches/release"));

    const gitman::project_definition& beta { document.projects[1] };
    REQUIRE(u8_equal(beta.id.value, u8"beta"));
    REQUIRE(u8_equal(beta.path.original, u8"relative/beta/"));
    REQUIRE(u8_equal(beta.display_name, u8"beta"));
    REQUIRE(beta.hint == gitman::vcs_hint::automatic);
    REQUIRE(beta.enabled);
    REQUIRE_FALSE(beta.preferred_remote.has_value());
    REQUIRE(beta.svn_switch_targets.empty());
}

TEST_CASE("Schema parser reads workspace settings and keeps unknown keys", "[workspace][schema][settings]")
{
    std::u8string source { load_fixture("workspace-settings.version-list") };
#if !defined(_WIN32)
    // fixture는 Windows 꼴로 적혀 있다. POSIX에서 `C:/...`는 절대 경로가 아니므로 이 OS의 꼴로 옮겨 읽는다.
    replace_text(source, u8"C:/Program Files/Git/cmd/git.exe", gitman::test::native_executable(u8"C:/Program Files/Git/cmd/git.exe"));
    replace_text(source, u8"C:/repositories/alpha", gitman::test::native_path(u8"C:/repositories/alpha"));
#endif
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };

    REQUIRE(result.document.has_value());
    REQUIRE_FALSE(result.has_errors());
    REQUIRE(result.document->projects.size() == 1);
    REQUIRE(result.document->settings.git_executable == std::optional<std::u8string> { gitman::test::native_executable(u8"C:/Program Files/Git/cmd/git.exe") });
    // 빈 값도 유효한 정의다("자동 탐색을 쓴다"). 키가 있으면 override로 읽는다.
    REQUIRE(result.document->settings.svn_executable == std::optional<std::u8string> { std::u8string {} });
    REQUIRE_FALSE(result.document->settings.empty());
    // 원문 byte를 그대로 보존해야 저장 시 알 수 없는 키를 되돌려 쓸 수 있다.
    REQUIRE(u8_equal(result.shadow.source_json, source));

    const gitman::diagnostic* unknown { find_diagnostic(result, gitman::diagnostic_code::unknown_field, u8"/settings/future~1option~0v2") };
    REQUIRE(unknown != nullptr);
    REQUIRE(unknown->severity == gitman::diagnostic_severity::warning);
    REQUIRE_FALSE(unknown->source.project_index.has_value());
}

TEST_CASE("Documents without settings keep working with defaults", "[workspace][schema][settings]")
{
    // 스키마 버전을 올리지 않았으므로 `settings`를 모르는 기존 문서도 그대로 열린다.
    for (const std::string_view fixture : { std::string_view { "valid-complete.version-list" }, std::string_view { "unknown-fields.version-list" } })
    {
        const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(load_fixture(fixture), test_document_path) };
        REQUIRE(result.document.has_value());
        REQUIRE(result.document->settings.empty());
    }

    constexpr std::u8string_view explicit_null { u8"{\"schema_version\":1,\"settings\":null,\"projects\":[]}" };
    const gitman::workspace_document_parse_result null_result { gitman::parse_workspace_document_json(explicit_null, test_document_path) };
    REQUIRE(null_result.document.has_value());
    REQUIRE(null_result.document->settings.empty());
    // `null`은 "값 없음"이므로 경고를 만들지 않는다.
    REQUIRE_FALSE(null_result.has_warnings());
    REQUIRE_FALSE(null_result.has_errors());
}

TEST_CASE("The log file setting defaults to on and accepts booleans only", "[workspace][schema][settings]")
{
    // 기본은 켬이라 필드가 없어도 파일 로그를 남긴다 (app-shell-design A4.5).
    constexpr std::u8string_view missing { u8"{\"schema_version\":1,\"projects\":[]}" };
    const gitman::workspace_document_parse_result default_result { gitman::parse_workspace_document_json(missing, test_document_path) };
    REQUIRE(default_result.document.has_value());
    // 키가 없으면 override도 없다. 유효 값은 앱 설정(기본 켬)이 정한다.
    REQUIRE(default_result.document->settings.write_log_files.has_value() == false);
    REQUIRE(default_result.document->settings.empty());

    constexpr std::u8string_view disabled { u8"{\"schema_version\":1,\"settings\":{\"write_log_files\":false},\"projects\":[]}" };
    const gitman::workspace_document_parse_result disabled_result { gitman::parse_workspace_document_json(disabled, test_document_path) };
    REQUIRE(disabled_result.document.has_value());
    REQUIRE(disabled_result.document->settings.write_log_files == std::optional<bool> { false });
    REQUIRE_FALSE(disabled_result.document->settings.empty());
    // 알려진 필드이므로 알 수 없는 키 경고를 만들지 않는다.
    REQUIRE_FALSE(disabled_result.has_warnings());

    constexpr std::u8string_view wrong_type { u8"{\"schema_version\":1,\"settings\":{\"write_log_files\":\"yes\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result wrong_result { gitman::parse_workspace_document_json(wrong_type, test_document_path) };
    REQUIRE(wrong_result.has_errors());
}

TEST_CASE("Settings executables must be absolute or empty", "[workspace][schema][settings]")
{
    // 상대 경로는 실행 시점의 현재 디렉터리에 따라 다른 프로그램을 가리킬 수 있다.
    constexpr std::u8string_view relative { u8"{\"schema_version\":1,\"settings\":{\"git_executable\":\"git.exe\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result relative_result { gitman::parse_workspace_document_json(relative, test_document_path) };
    REQUIRE(relative_result.has_errors());
    const gitman::diagnostic* rejected { find_diagnostic(relative_result, gitman::diagnostic_code::vcs_tool_path_invalid, u8"/settings/git_executable") };
    REQUIRE(rejected != nullptr);
    REQUIRE(rejected->severity == gitman::diagnostic_severity::error);
    // 거부한 값은 문서에 남기지 않는다.
    REQUIRE(relative_result.document.has_value());
    REQUIRE(relative_result.document->settings.git_executable.has_value() == false);

    constexpr std::u8string_view wrong_type { u8"{\"schema_version\":1,\"settings\":{\"svn_executable\":7},\"projects\":[]}" };
    const gitman::workspace_document_parse_result type_result { gitman::parse_workspace_document_json(wrong_type, test_document_path) };
    REQUIRE(find_diagnostic(type_result, gitman::diagnostic_code::invalid_project_field, u8"/settings/svn_executable") != nullptr);

    constexpr std::u8string_view wrong_root { u8"{\"schema_version\":1,\"settings\":[],\"projects\":[]}" };
    const gitman::workspace_document_parse_result root_result { gitman::parse_workspace_document_json(wrong_root, test_document_path) };
    REQUIRE(find_diagnostic(root_result, gitman::diagnostic_code::invalid_project_field, u8"/settings") != nullptr);

#if defined(_WIN32)
    constexpr std::u8string_view unc { u8"{\"schema_version\":1,\"settings\":{\"svn_executable\":\"\\\\\\\\build\\\\tools\\\\svn.exe\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result unc_result { gitman::parse_workspace_document_json(unc, test_document_path) };
    REQUIRE_FALSE(unc_result.has_errors());
    REQUIRE(unc_result.document.has_value());
    REQUIRE(unc_result.document->settings.svn_executable == std::optional<std::u8string> { u8"\\\\build\\tools\\svn.exe" });
#else
    // POSIX는 `/`로 시작하는 경로만 절대 경로다. Windows의 드라이브 경로는 거부한다.
    constexpr std::u8string_view posix { u8"{\"schema_version\":1,\"settings\":{\"svn_executable\":\"/opt/build/tools/svn\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result posix_result { gitman::parse_workspace_document_json(posix, test_document_path) };
    REQUIRE_FALSE(posix_result.has_errors());
    REQUIRE(posix_result.document.has_value());
    REQUIRE(posix_result.document->settings.svn_executable == std::optional<std::u8string> { u8"/opt/build/tools/svn" });

    constexpr std::u8string_view drive { u8"{\"schema_version\":1,\"settings\":{\"svn_executable\":\"C:\\\\tools\\\\svn.exe\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result drive_result { gitman::parse_workspace_document_json(drive, test_document_path) };
    REQUIRE(find_diagnostic(drive_result, gitman::diagnostic_code::vcs_tool_path_invalid, u8"/settings/svn_executable") != nullptr);
#endif
}

TEST_CASE("The settings query timeout accepts the allowed range and warns otherwise", "[workspace][schema][settings]")
{
    // 정상 범위(10~3600초)의 값은 그대로 읽는다 (field-feedback-design 1.3).
    constexpr std::u8string_view valid { u8"{\"schema_version\":1,\"settings\":{\"query_timeout_seconds\":900},\"projects\":[]}" };
    const gitman::workspace_document_parse_result valid_result { gitman::parse_workspace_document_json(valid, test_document_path) };
    REQUIRE_FALSE(valid_result.has_errors());
    REQUIRE_FALSE(valid_result.has_warnings());
    REQUIRE(valid_result.document.has_value());
    REQUIRE(valid_result.document->settings.query_timeout_seconds == std::optional<std::int32_t> { 900 });
    REQUIRE_FALSE(valid_result.document->settings.empty());

    // 범위 밖·잘못된 타입은 경고만 남기고 기본값(값 없음)을 쓴다. 문서 열기는
    // 실패하지 않는다.
    constexpr std::u8string_view out_of_range { u8"{\"schema_version\":1,\"settings\":{\"query_timeout_seconds\":9999},\"projects\":[]}" };
    const gitman::workspace_document_parse_result range_result { gitman::parse_workspace_document_json(out_of_range, test_document_path) };
    REQUIRE_FALSE(range_result.has_errors());
    REQUIRE(range_result.has_warnings());
    REQUIRE(range_result.document.has_value());
    REQUIRE(range_result.document->settings.query_timeout_seconds.has_value() == false);
    REQUIRE(find_diagnostic(range_result, gitman::diagnostic_code::invalid_project_field, u8"/settings/query_timeout_seconds") != nullptr);

    constexpr std::u8string_view wrong_type { u8"{\"schema_version\":1,\"settings\":{\"query_timeout_seconds\":\"600\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result type_result { gitman::parse_workspace_document_json(wrong_type, test_document_path) };
    REQUIRE_FALSE(type_result.has_errors());
    REQUIRE(type_result.document.has_value());
    REQUIRE(type_result.document->settings.query_timeout_seconds.has_value() == false);
    REQUIRE(find_diagnostic(type_result, gitman::diagnostic_code::invalid_project_field, u8"/settings/query_timeout_seconds") != nullptr);
}

TEST_CASE("Schema parser reads the document appearance override", "[workspace][schema][settings]")
{
    // 정의한 키만 override다 (settings-tabs-and-appearance-scope-design S2.2).
    constexpr std::u8string_view source { u8"{\"schema_version\":1,\"appearance\":{\"theme\":\"light\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };
    REQUIRE(result.document.has_value());
    REQUIRE_FALSE(result.has_errors());
    REQUIRE(result.document->appearance.theme == std::optional<gitman::theme_preference> { gitman::theme_preference::light });
    REQUIRE_FALSE(result.document->appearance.accent_id.has_value());

    // 모르는 값은 경고 하나를 남기고 앱 설정을 따른다. 문서 열기는 막지 않는다.
    constexpr std::u8string_view broken { u8"{\"schema_version\":1,\"appearance\":{\"theme\":\"neon\",\"accent\":\"blue\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result broken_result { gitman::parse_workspace_document_json(broken, test_document_path) };
    REQUIRE(broken_result.document.has_value());
    REQUIRE_FALSE(broken_result.has_errors());
    REQUIRE(broken_result.has_warnings());
    REQUIRE_FALSE(broken_result.document->appearance.theme.has_value());
    REQUIRE(broken_result.document->appearance.accent_id == std::optional<std::u8string> { u8"blue" });

    // appearance가 없는 문서는 그대로 앱 설정을 따른다.
    constexpr std::u8string_view without { u8"{\"schema_version\":1,\"projects\":[]}" };
    const gitman::workspace_document_parse_result without_result { gitman::parse_workspace_document_json(without, test_document_path) };
    REQUIRE(without_result.document.has_value());
    REQUIRE(without_result.document->appearance.empty());
}

TEST_CASE("Schema parser accepts minimal and empty documents", "[workspace][schema]")
{
    constexpr std::u8string_view source { u8"{\"schema_version\":1,\"projects\":[]}" };
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };

    REQUIRE(result.document.has_value());
    REQUIRE(result.document->projects.empty());
    REQUIRE_FALSE(result.has_errors());
    REQUIRE_FALSE(result.has_warnings());
    REQUIRE(u8_equal(result.shadow.source_json, source));
}

TEST_CASE("Schema parser rejects malformed JSON and invalid roots", "[workspace][schema]")
{
    const std::u8string malformed_source { load_fixture("malformed.version-list") };
    const gitman::workspace_document_parse_result malformed { gitman::parse_workspace_document_json(malformed_source, test_document_path) };
    REQUIRE_FALSE(malformed.document.has_value());
    REQUIRE(malformed.has_errors());
    REQUIRE(find_diagnostic(malformed, gitman::diagnostic_code::malformed_document, u8"") != nullptr);
    REQUIRE(u8_equal(malformed.shadow.source_json, malformed_source));

    constexpr std::u8string_view array_root_source { u8"[]" };
    const gitman::workspace_document_parse_result array_root { gitman::parse_workspace_document_json(array_root_source, test_document_path) };
    REQUIRE_FALSE(array_root.document.has_value());
    REQUIRE(find_diagnostic(array_root, gitman::diagnostic_code::invalid_document_root, u8"") != nullptr);

    std::u8string invalid_utf8_source { u8"{\"schema_version\":1,\"projects\":[{\"id\":\"" };
    invalid_utf8_source.push_back(static_cast<char8_t>(0xff));
    invalid_utf8_source.append(u8"\",\"path\":\"repo\"}]}");
    const gitman::workspace_document_parse_result invalid_utf8 { gitman::parse_workspace_document_json(invalid_utf8_source, test_document_path) };
    REQUIRE_FALSE(invalid_utf8.document.has_value());
    REQUIRE(find_diagnostic(invalid_utf8, gitman::diagnostic_code::malformed_document, u8"") != nullptr);
    REQUIRE(u8_equal(invalid_utf8.shadow.source_json, invalid_utf8_source));
}

TEST_CASE("Schema parser rejects invalid document contracts", "[workspace][schema]")
{
    constexpr std::array cases {
        document_error_case { u8"{\"projects\":[]}", gitman::diagnostic_code::missing_schema_version, u8"/schema_version" },
        document_error_case { u8"{\"schema_version\":\"1\",\"projects\":[]}", gitman::diagnostic_code::invalid_schema_version, u8"/schema_version" },
        document_error_case { u8"{\"schema_version\":1.0,\"projects\":[]}", gitman::diagnostic_code::invalid_schema_version, u8"/schema_version" },
        document_error_case { u8"{\"schema_version\":1}", gitman::diagnostic_code::missing_projects, u8"/projects" },
        document_error_case { u8"{\"schema_version\":1,\"projects\":{}}", gitman::diagnostic_code::invalid_projects, u8"/projects" },
    };

    for (std::size_t index = 0; index < cases.size(); ++index)
    {
        CAPTURE(index);
        const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(cases[index].source, test_document_path) };
        REQUIRE_FALSE(result.document.has_value());
        REQUIRE(result.has_errors());
        const gitman::diagnostic* diagnostic { find_diagnostic(result, cases[index].code, cases[index].json_pointer) };
        REQUIRE(diagnostic != nullptr);
        REQUIRE(diagnostic->severity == gitman::diagnostic_severity::error);
        REQUIRE(u8_equal(diagnostic->source.document_path, test_document_path));
    }
}

TEST_CASE("Schema parser rejects unsupported versions without changing source", "[workspace][schema]")
{
    const std::u8string legacy_source { load_fixture("legacy-version.version-list") };
    const gitman::workspace_document_parse_result legacy { gitman::parse_workspace_document_json(legacy_source, test_document_path) };
    REQUIRE_FALSE(legacy.document.has_value());
    REQUIRE(find_diagnostic(legacy, gitman::diagnostic_code::unsupported_legacy_schema, u8"/schema_version") != nullptr);
    REQUIRE(u8_equal(legacy.shadow.source_json, legacy_source));

    constexpr std::u8string_view negative_source { u8"{\"schema_version\":-1,\"projects\":[]}" };
    const gitman::workspace_document_parse_result negative { gitman::parse_workspace_document_json(negative_source, test_document_path) };
    REQUIRE_FALSE(negative.document.has_value());
    REQUIRE(find_diagnostic(negative, gitman::diagnostic_code::unsupported_legacy_schema, u8"/schema_version") != nullptr);
    REQUIRE(u8_equal(negative.shadow.source_json, negative_source));

    const std::u8string future_source { load_fixture("future-version.version-list") };
    const gitman::workspace_document_parse_result future { gitman::parse_workspace_document_json(future_source, test_document_path) };
    REQUIRE_FALSE(future.document.has_value());
    REQUIRE(find_diagnostic(future, gitman::diagnostic_code::unsupported_future_schema, u8"/schema_version") != nullptr);
    REQUIRE(u8_equal(future.shadow.source_json, future_source));
}

TEST_CASE("Schema parser returns valid projects from partially invalid input", "[workspace][schema]")
{
    const std::u8string source { load_fixture("partial-invalid.version-list") };
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };

    REQUIRE(result.document.has_value());
    REQUIRE(result.has_errors());
    REQUIRE_FALSE(result.has_warnings());
    REQUIRE(result.document->projects.size() == 2);
    REQUIRE(u8_equal(result.document->projects[0].id.value, u8"valid-a"));
    REQUIRE(u8_equal(result.document->projects[1].id.value, u8"valid-b"));
    REQUIRE(result.diagnostics.size() == 4);

    const gitman::diagnostic* missing_id { find_diagnostic(result, gitman::diagnostic_code::missing_project_field, u8"/projects/1/id") };
    REQUIRE(missing_id != nullptr);
    REQUIRE(missing_id->source.project_index == 1);
    REQUIRE_FALSE(missing_id->source.project_id.has_value());

    const gitman::diagnostic* duplicate_id { find_diagnostic(result, gitman::diagnostic_code::duplicate_project_id, u8"/projects/3/id") };
    REQUIRE(duplicate_id != nullptr);
    REQUIRE(duplicate_id->source.project_index == 3);
    REQUIRE(duplicate_id->source.project_id.has_value());
    REQUIRE(u8_equal(*duplicate_id->source.project_id, u8"valid-a"));

    const gitman::diagnostic* invalid_hint { find_diagnostic(result, gitman::diagnostic_code::invalid_vcs_hint, u8"/projects/4/vcs_hint") };
    REQUIRE(invalid_hint != nullptr);
    REQUIRE(invalid_hint->source.project_index == 4);
    REQUIRE(invalid_hint->source.project_id.has_value());
    REQUIRE(u8_equal(*invalid_hint->source.project_id, u8"invalid-hint"));

    const gitman::diagnostic* invalid_item { find_diagnostic(result, gitman::diagnostic_code::invalid_project_field, u8"/projects/5") };
    REQUIRE(invalid_item != nullptr);
    REQUIRE(invalid_item->source.project_index == 5);
}

TEST_CASE("Schema parser validates every project field", "[workspace][schema]")
{
    constexpr std::array cases {
        project_error_case { u8"{\"path\":\"repo\"}", gitman::diagnostic_code::missing_project_field, u8"/projects/0/id" },
        project_error_case { u8"{\"id\":42,\"path\":\"repo\"}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/id" },
        project_error_case { u8"{\"id\":\"\",\"path\":\"repo\"}", gitman::diagnostic_code::invalid_project_id, u8"/projects/0/id" },
        project_error_case { u8"{\"id\":\"project\"}", gitman::diagnostic_code::missing_project_field, u8"/projects/0/path" },
        project_error_case { u8"{\"id\":\"project\",\"path\":42}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/path" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"\"}", gitman::diagnostic_code::invalid_project_path, u8"/projects/0/path" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"repo\",\"display_name\":null}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/display_name" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"repo\",\"vcs_hint\":\"hg\"}", gitman::diagnostic_code::invalid_vcs_hint, u8"/projects/0/vcs_hint" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"repo\",\"enabled\":\"true\"}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/enabled" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"repo\",\"preferred_remote\":42}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/preferred_remote" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"repo\",\"svn_switch_targets\":{}}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/svn_switch_targets" },
        project_error_case { u8"{\"id\":\"project\",\"path\":\"repo\",\"svn_switch_targets\":[42]}", gitman::diagnostic_code::invalid_project_field, u8"/projects/0/svn_switch_targets/0" },
    };

    for (std::size_t index = 0; index < cases.size(); ++index)
    {
        CAPTURE(index);
        const std::u8string source { document_with_project(cases[index].project_json) };
        const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };
        REQUIRE(result.document.has_value());
        REQUIRE(result.document->projects.empty());
        REQUIRE(result.has_errors());
        const gitman::diagnostic* diagnostic { find_diagnostic(result, cases[index].code, cases[index].json_pointer) };
        REQUIRE(diagnostic != nullptr);
        REQUIRE(diagnostic->source.project_index == 0);
    }
}

TEST_CASE("Schema parser warns about unknown fields and preserves source bytes", "[workspace][schema]")
{
    const std::u8string source { load_fixture("unknown-fields.version-list") };
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };

    REQUIRE(result.document.has_value());
    REQUIRE(result.document->projects.size() == 1);
    REQUIRE_FALSE(result.has_errors());
    REQUIRE(result.has_warnings());
    REQUIRE(result.diagnostics.size() == 2);
    REQUIRE(u8_equal(result.shadow.source_json, source));

    const gitman::diagnostic* top_level { find_diagnostic(result, gitman::diagnostic_code::unknown_field, u8"/future~1settings~0v2") };
    REQUIRE(top_level != nullptr);
    REQUIRE(top_level->severity == gitman::diagnostic_severity::warning);
    REQUIRE_FALSE(top_level->source.project_index.has_value());
    REQUIRE_FALSE(top_level->source.project_id.has_value());

    const gitman::diagnostic* project_field { find_diagnostic(result, gitman::diagnostic_code::unknown_field, u8"/projects/0/project~1option~0v2") };
    REQUIRE(project_field != nullptr);
    REQUIRE(project_field->severity == gitman::diagnostic_severity::warning);
    REQUIRE(project_field->source.project_index == 0);
    REQUIRE(project_field->source.project_id.has_value());
    REQUIRE(u8_equal(*project_field->source.project_id, u8"alpha"));
}

TEST_CASE("Schema parser reads the document font override", "[workspace][schema][settings][font]")
{
    // 정의한 키만 override다 (2026-08-23 지시).
    constexpr std::u8string_view source { u8"{\"schema_version\":1,\"fonts\":{\"code\":\"Cascadia Code\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result result { gitman::parse_workspace_document_json(source, test_document_path) };
    REQUIRE(result.document.has_value());
    REQUIRE_FALSE(result.has_errors());
    REQUIRE(result.document->fonts.code_family == std::optional<std::u8string> { u8"Cascadia Code" });
    REQUIRE_FALSE(result.document->fonts.ui_family.has_value());

    // 빈 이름도 정의다 — "이 문서는 내장 글꼴을 쓴다"는 뜻이라 앱 설정을 따르는
    // 것과 구별되어야 한다.
    constexpr std::u8string_view embedded { u8"{\"schema_version\":1,\"fonts\":{\"ui\":\"\"},\"projects\":[]}" };
    const gitman::workspace_document_parse_result embedded_result { gitman::parse_workspace_document_json(embedded, test_document_path) };
    REQUIRE(embedded_result.document.has_value());
    REQUIRE(embedded_result.document->fonts.ui_family == std::optional<std::u8string> { u8"" });

    // 값이 문자열이 아니면 경고 하나를 남기고 앱 설정을 따른다. 문서 열기는 막지 않는다.
    constexpr std::u8string_view broken { u8"{\"schema_version\":1,\"fonts\":{\"ui\":7},\"projects\":[]}" };
    const gitman::workspace_document_parse_result broken_result { gitman::parse_workspace_document_json(broken, test_document_path) };
    REQUIRE(broken_result.document.has_value());
    REQUIRE_FALSE(broken_result.has_errors());
    REQUIRE(broken_result.has_warnings());
    REQUIRE_FALSE(broken_result.document->fonts.ui_family.has_value());

    // fonts가 없는 문서는 그대로 앱 설정을 따른다.
    constexpr std::u8string_view without { u8"{\"schema_version\":1,\"projects\":[]}" };
    const gitman::workspace_document_parse_result without_result { gitman::parse_workspace_document_json(without, test_document_path) };
    REQUIRE(without_result.document.has_value());
    REQUIRE(without_result.document->fonts.empty());
}
