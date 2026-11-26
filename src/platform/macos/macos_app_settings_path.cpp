#include "platform/win32/win32_app_settings_path.h"

#include "domain/app_settings.h"
#include "platform/macos/posix_file.h"

// `platform/win32/win32_app_settings_path.h`의 macOS 구현이다. Windows 판은 실행 파일 옆에 두지만, 앱 번들 안은 서명으로
// 봉인되고 `/Applications`는 쓸 수 없는 자리라 사용자 자료 폴더 `~/Library/Application Support/gitman`에 둔다.
namespace gitman::win32 {
    std::u8string app_settings_file_path()
    {
        const std::u8string directory { macos::library_directory(u8"Application Support/gitman") };
        if (directory.empty())
            return {};
        // 설정 저장소는 폴더를 만들지 않는다. 처음 저장할 때 폴더가 있어야 하므로 여기서 준비한다. 만들지 못하면 저장이
        // 실패를 보고한다.
        int error { 0 };
        static_cast<void>(macos::create_directory_tree(directory, error));
        std::u8string path { directory };
        path.push_back(u8'/');
        path.append(app_settings_file_name);
        return path;
    }
} // namespace gitman::win32
