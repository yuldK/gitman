#include "platform/win32/win32_vcs_file_probe.h"

#include "helpers/platform_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>

TEST_CASE("The process environment lookup separates undefined from empty variables", "[function_buttons][t6][win32]")
{
    // 운영 조립이 `${env:}`에 넘기는 읽기다. 미정의만 거부하므로 빈 값과 갈라야 한다
    // (function-buttons-design 3.3). 끝나면 프로세스 환경을 처음 상태로 되돌린다.
    const std::u8string_view name { u8"GITMAN_T6_ENVIRONMENT_PROBE" };
    const gitman::test::scoped_environment_variable restorer { name, std::nullopt };
    REQUIRE_FALSE(gitman::win32::find_environment_variable(name).has_value());
    REQUIRE(gitman::win32::read_environment_variable(name).empty());

    REQUIRE(gitman::test::set_environment_variable(name, std::u8string_view {}));
    REQUIRE(gitman::win32::find_environment_variable(name) == std::optional<std::u8string> { std::u8string {} });

    REQUIRE(gitman::test::set_environment_variable(name, u8"값"));
    REQUIRE(gitman::win32::find_environment_variable(name) == std::optional<std::u8string> { std::u8string { u8"값" } });
    REQUIRE(gitman::win32::read_environment_variable(name) == u8"값");
}
