#include "platform/win32/win32_text_transcoder.h"

// `platform/win32/win32_text_transcoder.h`의 macOS 구현이다. macOS의 Git·SVN 출력은 UTF-8이고 Windows의 활성 code page에
// 해당하는 옛 인코딩이 없다. UTF-8이 아닌 byte는 변환하지 않고 호출자가 U+FFFD로 대체한다.
namespace gitman::win32 {
    namespace {
        class utf8_only_transcoder final : public text_transcoder
        {
        public:
            [[nodiscard]] std::optional<std::u8string> to_utf8(const std::u8string_view bytes) noexcept override
            {
                static_cast<void>(bytes);
                return std::nullopt;
            }
        };
    } // namespace

    std::unique_ptr<text_transcoder> make_active_code_page_transcoder()
    {
        return std::make_unique<utf8_only_transcoder>();
    }
} // namespace gitman::win32
