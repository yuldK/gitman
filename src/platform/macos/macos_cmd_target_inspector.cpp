#include "platform/win32/win32_cmd_target_inspector.h"

// `platform/win32/win32_cmd_target_inspector.h`의 macOS 구현이다. cmd 전용 조립은 `program`이 `cmd.exe`일 때만 서는데
// (function-buttons-design 4.3) macOS에는 cmd.exe가 없어 `is_cmd_program`이 늘 거짓이다. 그래서 조회가 불릴 일이 없고,
// 불리더라도 확인하지 못한 것(`failed`)으로 답해 배치 파일을 확인하지 못했다는 경고 쪽으로 물러선다.
namespace gitman::win32 {
    namespace {
        class unsupported_cmd_target_inspector final : public cmd_target_inspector
        {
        public:
            [[nodiscard]] cmd_inspection_result inspect(const cmd_target_query& query, const process_cancellation_token& token) override
            {
                static_cast<void>(query);
                if (token.cancelled())
                    return { cmd_inspection_outcome::cancelled, {} };
                return { cmd_inspection_outcome::failed, {} };
            }
        };
    } // namespace

    std::unique_ptr<cmd_target_inspector> make_cmd_target_inspector(std::u8string executable, const std::chrono::milliseconds timeout)
    {
        static_cast<void>(executable);
        static_cast<void>(timeout);
        return std::make_unique<unsupported_cmd_target_inspector>();
    }

    std::optional<int> run_cmd_target_probe(const std::span<const std::u8string> arguments)
    {
        // 보조 조회 모드가 없다. 일반 앱 인자로 넘긴다.
        static_cast<void>(arguments);
        return std::nullopt;
    }
} // namespace gitman::win32
