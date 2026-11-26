#include "platform/win32/gitman_delegate.h"

#include "application/app_commands.h"
#include "application/application_options.h"
#include "platform/win32/project_file_system.h"
#include "platform/win32/win32_file_association.h"

#include "luil/text/fonts.h"

#import <AppKit/AppKit.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

// `platform/win32/gitman_delegate.h`의 macOS 구현이다. 창 사건을 앱 메시지로 바꾸는 부분은 Windows 판과 같고, OS 대화 상자는
// NSOpenPanel, 외부 열기는 NSWorkspace(Finder·VS Code)다. luil의 macOS host는 메인 thread(UI thread)에서 delegate를 부르므로
// 패널을 모달로 바로 연다.
namespace gitman::win32 {
    namespace {
        // logic으로 보내는 메시지 하나다. 어느 intent든 같은 상자에 담아 나른다.
        template<typename intent_type>
        void post_intent(luil::win32::app_host& host, intent_type intent)
        {
            host.post_app_message(luil::app_message { logic_message { std::move(intent) } });
        }

        NSString* ns_string(const std::u8string_view text)
        {
            NSString* const value { [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding] };
            return value != nil ? value : @"";
        }

        std::optional<std::u8string> file_system_path(NSURL* const url)
        {
            if (url == nil || url.isFileURL == NO)
                return std::nullopt;
            const char* const path { url.fileSystemRepresentation };
            if (path == nullptr)
                return std::nullopt;
            return std::u8string { reinterpret_cast<const char8_t*>(path) };
        }

        std::optional<std::u8string> run_panel(NSOpenPanel* const panel)
        {
            if ([panel runModal] != NSModalResponseOK)
                return std::nullopt;
            return file_system_path(panel.URLs.firstObject);
        }

        [[nodiscard]] std::optional<std::u8string> choose_workspace_document()
        {
            @autoreleasepool
            {
                NSOpenPanel* const panel { [NSOpenPanel openPanel] };
                panel.canChooseFiles = YES;
                panel.canChooseDirectories = NO;
                panel.allowsMultipleSelection = NO;
                panel.allowedFileTypes = @[ @"version-list" ];
                panel.message = @".version-list 문서 열기";
                return run_panel(panel);
            }
        }

        // 탐색 등록의 스캔 폴더 고르기다. 시작 폴더를 주면 거기서 연다 (없거나 열지 못하면 패널의 기본 자리다).
        [[nodiscard]] std::optional<std::u8string> choose_folder(const std::u8string_view title, const std::u8string& initial)
        {
            @autoreleasepool
            {
                NSOpenPanel* const panel { [NSOpenPanel openPanel] };
                panel.canChooseFiles = NO;
                panel.canChooseDirectories = YES;
                panel.allowsMultipleSelection = NO;
                panel.canCreateDirectories = YES;
                panel.message = ns_string(title);
                if (initial.empty() == false)
                    panel.directoryURL = [NSURL fileURLWithPath:ns_string(initial) isDirectory:YES];
                return run_panel(panel);
            }
        }

        // 실행 파일 고르기다. 앱 번들(`.app`)은 열어 보지 않고 폴더처럼 들어가게 한다 — 실행 파일은 번들 안의 것을 직접 고른다.
        // 존재하는 파일만 돌아오므로 logic은 형식 검증만 다시 한다 (stage-8-plan 5.1).
        [[nodiscard]] std::optional<std::u8string> choose_executable_file(const std::u8string_view title)
        {
            @autoreleasepool
            {
                NSOpenPanel* const panel { [NSOpenPanel openPanel] };
                panel.canChooseFiles = YES;
                panel.canChooseDirectories = NO;
                panel.allowsMultipleSelection = NO;
                panel.treatsFilePackagesAsDirectories = YES;
                panel.message = ns_string(title);
                return run_panel(panel);
            }
        }

        // 환경설정 dialog의 연결 등록·해제다 (REQ-016). Launch Services 호출은 짧은 로컬 작업이라 UI thread에서 곧바로
        // 수행하고, 결과는 logic을 거쳐 앱 스타일 알림 dialog로 알린다 (app-shell-design A3.2).
        void execute_file_association_command(luil::win32::app_host& host, const bool register_association)
        {
            const file_association_outcome outcome { register_association ? register_file_association(current_executable_path()) : unregister_file_association() };

            show_notice_intent notice {};
            notice.title = u8"파일 연결";
            notice.error = outcome.succeeded == false;
            if (outcome.succeeded)
                notice.lines.push_back(
                    register_association ? std::u8string { u8".version-list 문서가 이 프로그램에 연결되었습니다." } : std::u8string { u8".version-list 연결이 이 프로그램에 있지 않습니다." });
            else
            {
                notice.lines.push_back(register_association ? std::u8string { u8"연결 등록에 실패했습니다." } : std::u8string { u8"연결 제거에 실패했습니다." });
                for (const diagnostic& value : outcome.diagnostics)
                    notice.lines.push_back(value.message);
            }

            post_intent(host, std::move(notice));
        }

        // 외부 열기다 (field-feedback-design 2.3). Windows 판의 탐색기 자리는 Finder다: 대상을 선택한 채 열기는 Finder 창에서
        // 그 항목을 고른 채 보이고, 폴더 열기는 폴더 자체를 연다. VS Code는 번들 식별자로 찾고 없으면 아무 일도 하지 않는다.
        void execute_open_external(const app_command command, const std::u8string& absolute_path) noexcept
        {
            @autoreleasepool
            {
                if (absolute_path.empty())
                    return;
                NSURL* const url { [NSURL fileURLWithPath:ns_string(absolute_path)] };
                if (url == nil)
                    return;
                NSWorkspace* const workspace { [NSWorkspace sharedWorkspace] };
                if (command == app_command::open_in_explorer_folder)
                {
                    static_cast<void>([workspace openURL:url]);
                    return;
                }
                if (command == app_command::open_in_explorer_select)
                {
                    [workspace activateFileViewerSelectingURLs:@[ url ]];
                    return;
                }
                NSURL* const code { [workspace URLForApplicationWithBundleIdentifier:@"com.microsoft.VSCode"] };
                if (code == nil)
                    return;
                NSWorkspaceOpenConfiguration* const configuration { [NSWorkspaceOpenConfiguration configuration] };
                [workspace openURLs:@[ url ] withApplicationAtURL:code configuration:configuration completionHandler:nil];
            }
        }
    } // namespace

    window_placement to_gitman_placement(const luil::win32::window_placement& placement) noexcept
    {
        window_placement converted {};
        converted.x = static_cast<std::int32_t>(placement.x);
        converted.y = static_cast<std::int32_t>(placement.y);
        converted.width = static_cast<std::int32_t>(placement.width);
        converted.height = static_cast<std::int32_t>(placement.height);
        converted.maximized = placement.maximized;
        return converted;
    }

    luil::win32::window_placement to_luil_placement(const window_placement& placement) noexcept
    {
        luil::win32::window_placement converted {};
        converted.x = static_cast<int>(placement.x);
        converted.y = static_cast<int>(placement.y);
        converted.width = static_cast<int>(placement.width);
        converted.height = static_cast<int>(placement.height);
        converted.maximized = placement.maximized;
        return converted;
    }

    gitman_delegate::gitman_delegate(gitman_driver& driver, std::optional<std::u8string> startup_document)
        : driver_ { driver }
        , startup_document_ { std::move(startup_document) }
    {}

    void gitman_delegate::on_started(luil::win32::app_host& host)
    {
        // 첫 줄이 bind다. 이 뒤에야 worker 결과의 깨우기가 host에 닿는다 (설계 L3).
        driver_.bind_host(host);
        host_ = &host;
        // 앱 단위 설정 읽기 제출이다. logic thread의 `start()`가 아니라 이 메시지가 시작을 연다.
        post_intent(host, startup_intent {});
        // 글꼴 열거는 OS 호출이라 logic이 할 수 없다. luil이 Core Text로 한 번 열거한 목록을 그대로 나른다 (설계 L3 글꼴).
        post_intent(host, font_families_event { luil::installed_font_families() });
        if (startup_document_.has_value())
            post_intent(host, open_document_intent { absolute_workspace_document_path(*startup_document_) });
        // Finder의 열기로 시작했으면 그 문서다. 명령줄 문서보다 뒤라 사용자가 고른 것이 남는다.
        std::vector<std::u8string> pending { std::move(pending_documents_) };
        pending_documents_.clear();
        open_documents_from_system(pending);
    }

    void gitman_delegate::open_documents_from_system(const std::vector<std::u8string>& paths)
    {
        if (host_ == nullptr)
        {
            pending_documents_.insert(pending_documents_.end(), paths.begin(), paths.end());
            return;
        }
        // 한 창에 문서 하나다. 여럿이면 마지막 것이 남는다 (drag & drop과 같다).
        for (const std::u8string& path : paths)
            if (has_workspace_document_extension(path))
                post_intent(*host_, open_document_intent { absolute_workspace_document_path(path) });
    }

    void gitman_delegate::execute_app_ui_command(luil::win32::app_host& host, const luil::app_ui_command& command)
    {
        const std::optional<app_command> parsed { parse_app_command(command.command) };
        if (parsed.has_value() == false)
            return;

        switch (*parsed)
        {
        case app_command::show_open_document_dialog:
            if (std::optional<std::u8string> path { choose_workspace_document() }; path.has_value())
                post_intent(host, open_document_intent { absolute_workspace_document_path(*path) });
            return;
        case app_command::show_generate_scan_folder_picker:
            if (std::optional<std::u8string> folder { choose_folder(u8"저장소를 탐색할 폴더 선택", {}) }; folder.has_value())
                post_intent(host, set_generate_scan_root_intent { std::move(*folder) });
            return;
        case app_command::show_generate_location_picker:
            if (std::optional<std::u8string> folder { choose_folder(u8"문서를 저장할 폴더 선택", {}) }; folder.has_value())
                post_intent(host, set_generate_location_intent { std::move(*folder) });
            return;
        case app_command::show_discovery_folder_picker:
            // 시작 폴더는 tree를 지을 때 view에서 실어 보낸 문서 폴더다.
            if (std::optional<std::u8string> folder { choose_folder(u8"저장소를 탐색할 폴더 선택", command.argument) }; folder.has_value())
                post_intent(host, begin_discovery_intent { std::move(*folder) });
            return;
        case app_command::show_git_executable_picker:
            if (std::optional<std::u8string> path { choose_executable_file(u8"Git 실행 파일 선택") }; path.has_value())
                post_intent(host, set_settings_executable_intent { repository_kind::git, std::move(*path) });
            return;
        case app_command::show_svn_executable_picker:
            if (std::optional<std::u8string> path { choose_executable_file(u8"SVN 실행 파일 선택") }; path.has_value())
                post_intent(host, set_settings_executable_intent { repository_kind::subversion, std::move(*path) });
            return;
        case app_command::show_function_program_picker:
            // 고른 경로만 logic으로 돌아간다. 파일을 읽거나 실행하지 않는다 — 검증과 치환은 logic이 Apply에서 한다.
            if (std::optional<std::u8string> path { choose_executable_file(u8"기능 프로그램 선택") }; path.has_value())
                post_intent(host, set_function_editor_field_intent { function_editor_field::program, std::move(*path) });
            return;
        case app_command::register_file_association:
        case app_command::unregister_file_association:
            execute_file_association_command(host, *parsed == app_command::register_file_association);
            return;
        case app_command::open_in_vscode:
        case app_command::open_in_explorer_select:
        case app_command::open_in_explorer_folder:
            execute_open_external(*parsed, command.argument);
            // 메뉴 항목의 외부 열기는 "닫고 실행"이다 (설계 D3-A). popup의 select는 앱 명령 하나만 내므로 닫기를 여기서 잇는다.
            post_intent(host, close_context_menu_intent {});
            return;
        }
    }

    luil::app_message gitman_delegate::make_window_metrics_message(const float width, const float height, const float scale)
    {
        return luil::app_message { logic_message { window_metrics_intent { width, height, scale } } };
    }

    luil::app_message gitman_delegate::make_window_placement_message(const luil::win32::window_placement& placement)
    {
        // 크기가 양수가 아니면 복원에 쓸 수 없다. 빈 메시지는 게시되지 않는다.
        const window_placement converted { to_gitman_placement(placement) };
        if (converted.valid() == false)
            return {};
        return luil::app_message { logic_message { window_placement_intent { converted } } };
    }

    bool gitman_delegate::on_file_dropped(luil::win32::app_host& host, const std::u8string& path)
    {
        // 받는 element가 없는 드롭의 물러섬이다. 문서만 받고 나머지는 그대로 흘린다.
        if (has_workspace_document_extension(path) == false)
            return false;
        post_intent(host, open_document_intent { absolute_workspace_document_path(path) });
        return true;
    }
} // namespace gitman::win32
