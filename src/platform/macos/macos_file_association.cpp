#include "platform/win32/win32_file_association.h"

#include "platform/macos/posix_file.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>

#include <string>
#include <string_view>
#include <utility>

// `platform/win32/win32_file_association.h`의 macOS 구현이다 (REQ-016). macOS의 연결은 레지스트리가 아니라 Launch Services다.
//  - 앱 번들의 Info.plist가 `.version-list`의 문서 형식(UTI `io.github.yuldk.gitman.version-list`)을 내보내고 그 편집기로
//    자신을 적는다. 번들이 디스크에 있으면 Launch Services가 스스로 알아 Finder의 "다음으로 열기"에 선다.
//  - 등록은 번들을 Launch Services에 다시 알리고(`LSRegisterURL`) 그 형식의 기본 앱을 이 번들로 정한다.
//  - 제거는 할 수 없다. Launch Services에는 기본 앱을 "없음"으로 되돌리는 길이 없고, 다른 앱을 대신 고르는 것은 사용자의
//    몫이다 (Finder의 정보 가져오기 → 다음으로 열기). 그래서 제거는 까닭을 담은 실패로 답한다.
//  - `root_subkey`는 Windows 레지스트리의 자리라 쓰지 않는다.
namespace gitman::win32 {
    namespace {
        // Info.plist(`src/platform/macos/resources/Info.plist.in`)의 `UTExportedTypeDeclarations`와 같아야 한다.
        constexpr std::string_view document_type_identifier { "io.github.yuldk.gitman.version-list" };

        template<typename type>
        class cf_owned
        {
        public:
            explicit cf_owned(type value = nullptr) noexcept
                : value_ { value }
            {}

            cf_owned(const cf_owned&) = delete;
            cf_owned& operator=(const cf_owned&) = delete;

            ~cf_owned()
            {
                if (value_ != nullptr)
                    CFRelease(value_);
            }

            [[nodiscard]] type get() const noexcept
            {
                return value_;
            }

        private:
            type value_ { nullptr };
        };

        cf_owned<CFStringRef> make_cf_string(const std::string_view text)
        {
            return cf_owned<CFStringRef> {
                CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(text.data()), static_cast<CFIndex>(text.size()), kCFStringEncodingUTF8, false),
            };
        }

        std::string to_std_string(const CFStringRef value)
        {
            if (value == nullptr)
                return {};
            const CFIndex length { CFStringGetLength(value) };
            const CFIndex capacity { CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1 };
            std::string buffer(static_cast<std::size_t>(capacity), '\0');
            if (CFStringGetCString(value, buffer.data(), capacity, kCFStringEncodingUTF8) == false)
                return {};
            buffer.resize(std::char_traits<char>::length(buffer.c_str()));
            return buffer;
        }

        // 실행 파일 경로(`…/Gitman.app/Contents/MacOS/Gitman`)가 든 앱 번들의 경로다. 번들 밖이면 비어 있다.
        std::string bundle_path_of(const std::u8string_view executable_path)
        {
            const std::string executable { macos::to_narrow(executable_path) };
            constexpr std::string_view marker { "/Contents/MacOS/" };
            const std::size_t position { executable.rfind(marker) };
            if (position == std::string::npos || executable.substr(0, position).ends_with(".app") == false)
                return {};
            return executable.substr(0, position);
        }

        // 번들의 식별자다. 읽지 못하면 비어 있다.
        std::string bundle_identifier_of(const std::string& bundle_path)
        {
            const cf_owned<CFURLRef> url {
                CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(bundle_path.data()), static_cast<CFIndex>(bundle_path.size()), true),
            };
            if (url.get() == nullptr)
                return {};
            const cf_owned<CFBundleRef> bundle { CFBundleCreate(kCFAllocatorDefault, url.get()) };
            if (bundle.get() == nullptr)
                return {};
            return to_std_string(CFBundleGetIdentifier(bundle.get()));
        }

        diagnostic make_failure(std::u8string message)
        {
            diagnostic value {};
            value.code = diagnostic_code::operation_failed;
            value.severity = diagnostic_severity::error;
            value.message = std::move(message);
            return value;
        }

        file_association_outcome failure(std::u8string message)
        {
            file_association_outcome outcome {};
            outcome.diagnostics.push_back(make_failure(std::move(message)));
            return outcome;
        }

        // 이 형식의 지금 기본 앱 식별자다. 정해진 것이 없으면 비어 있다.
        std::string current_handler()
        {
            const cf_owned<CFStringRef> type { make_cf_string(document_type_identifier) };
            if (type.get() == nullptr)
                return {};
            // macOS 12부터 deprecated지만 배포 하한(11)에서 대신할 C API가 없다 (UTType + NSWorkspace는 12부터다).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            const cf_owned<CFStringRef> handler { LSCopyDefaultRoleHandlerForContentType(type.get(), kLSRolesAll) };
#pragma clang diagnostic pop
            return to_std_string(handler.get());
        }
    } // namespace

    file_association_outcome register_file_association(const std::u8string_view executable_path, const std::u8string_view root_subkey)
    {
        static_cast<void>(root_subkey);
        try
        {
            const std::string bundle_path { bundle_path_of(executable_path) };
            if (bundle_path.empty())
                return failure(u8"앱 번들(Gitman.app) 밖에서 실행해 파일 연결을 등록할 수 없습니다.");
            const std::string identifier { bundle_identifier_of(bundle_path) };
            if (identifier.empty())
                return failure(u8"앱 번들의 식별자를 읽지 못했습니다.");

            const cf_owned<CFURLRef> url {
                CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(bundle_path.data()), static_cast<CFIndex>(bundle_path.size()), true),
            };
            if (url.get() != nullptr)
                static_cast<void>(LSRegisterURL(url.get(), true));

            const cf_owned<CFStringRef> type { make_cf_string(document_type_identifier) };
            const cf_owned<CFStringRef> handler { make_cf_string(identifier) };
            if (type.get() == nullptr || handler.get() == nullptr)
                return failure(u8"파일 연결 값을 만들지 못했습니다.");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            const OSStatus status { LSSetDefaultRoleHandlerForContentType(type.get(), kLSRolesAll, handler.get()) };
#pragma clang diagnostic pop
            if (status != noErr)
            {
                file_association_outcome outcome { failure(u8"Launch Services가 기본 앱 지정을 거절했습니다.") };
                outcome.diagnostics.back().native_error = static_cast<std::uint32_t>(status);
                return outcome;
            }
            file_association_outcome outcome {};
            outcome.succeeded = true;
            return outcome;
        }
        catch (...)
        {
            return {};
        }
    }

    file_association_outcome unregister_file_association(const std::u8string_view root_subkey)
    {
        static_cast<void>(root_subkey);
        try
        {
            const std::string bundle_path { bundle_path_of(current_executable_path()) };
            const std::string identifier { bundle_path.empty() ? std::string {} : bundle_identifier_of(bundle_path) };
            const std::string handler { current_handler() };
            // 기본 앱이 이 앱이 아니면 지울 것이 없다 (Windows 판의 멱등과 같다).
            if (identifier.empty() == false && handler.empty() == false && handler != identifier)
            {
                file_association_outcome outcome {};
                outcome.succeeded = true;
                return outcome;
            }
            return failure(u8"macOS는 기본 앱을 지울 수 없습니다. Finder에서 .version-list 파일의 정보 가져오기 → 다음으로 열기로 다른 앱을 고르십시오.");
        }
        catch (...)
        {
            return {};
        }
    }

    bool file_association_registered(const std::u8string_view executable_path, const std::u8string_view root_subkey)
    {
        static_cast<void>(root_subkey);
        try
        {
            const std::string bundle_path { bundle_path_of(executable_path) };
            if (bundle_path.empty())
                return false;
            const std::string identifier { bundle_identifier_of(bundle_path) };
            return identifier.empty() == false && current_handler() == identifier;
        }
        catch (...)
        {
            return false;
        }
    }

    std::u8string current_executable_path()
    {
        return macos::current_executable_path();
    }
} // namespace gitman::win32
