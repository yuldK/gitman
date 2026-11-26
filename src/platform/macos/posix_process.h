#pragma once

#include "application/process_request.h"

#include <string>
#include <vector>

namespace gitman::macos {
    // `posix_spawn`에 넘길 `argv`·`envp`다. 문자열을 들고 있으므로 포인터 목록보다 오래 산다.
    struct spawn_arguments
    {
        std::vector<std::string> argument_storage {};
        std::vector<std::string> environment_storage {};
        std::vector<char*> argv {};
        std::vector<char*> envp {};
    };

    // 실행 파일과 인자로 `argv`(첫 항목은 실행 파일)를, 부모 환경에 override를 얹어 `envp`를 짓는다. POSIX의 환경 변수
    // 이름은 대소문자를 가린다. 요청 검사(`validate_process_request`)를 지난 값이라 NUL이 없다.
    [[nodiscard]] spawn_arguments make_spawn_arguments(
        const std::u8string& executable, const std::vector<std::u8string>& arguments, const std::vector<process_environment_override>& overrides);
} // namespace gitman::macos
