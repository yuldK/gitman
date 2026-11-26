#include "application/application_options.h"
#include "platform/win32/gitman_delegate.h"
#include "platform/win32/gitman_driver.h"
#include "platform/win32/win32_file_association.h"
#include "presentation/ui/gitman_caption.h"
#include "presentation/ui/gitman_policy.h"

#include "luil/macos/macos_app.h"

#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>

#include <optional>
#include <string>
#include <vector>

// gitman의 macOS 진입점이다 (Windows 판은 platform/win32/main.cpp). 메인 thread가 luil의 UI thread이고, run_application이 창이
// 닫혀 종료가 끝날 때까지 돈다. driver·policy·delegate는 Windows와 같은 객체다.

// Finder가 보내는 "문서 열기"(Apple Event `odoc`)를 받는다. luil의 macOS host는 이 사건을 앱에 넘기지 않으므로 gitman이 직접
// 건다. AppKit은 자기 처리기를 `finishLaunching` 안에서 걸므로 그 뒤, 차가운 시작의 첫 `odoc`이 배달되기 전인
// `NSApplicationWillFinishLaunchingNotification`에서 덮어쓴다.
@interface GitmanOpenDocumentsHandler : NSObject
- (instancetype)initWithDelegate:(gitman::win32::gitman_delegate*)delegate;
- (void)handleOpenDocuments:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply;
@end

@implementation GitmanOpenDocumentsHandler {
    gitman::win32::gitman_delegate* delegate_;
}

- (instancetype)initWithDelegate:(gitman::win32::gitman_delegate*)delegate
{
    self = [super init];
    if (self != nil)
        delegate_ = delegate;
    return self;
}

- (void)handleOpenDocuments:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply
{
    static_cast<void>(reply);
    NSAppleEventDescriptor* const list { [event paramDescriptorForKeyword:keyDirectObject] };
    if (list == nil)
        return;
    std::vector<std::u8string> paths {};
    const NSInteger count { list.numberOfItems };
    // 항목 하나만 보내면 목록이 아니라 그 항목 자체다 (`numberOfItems`가 0).
    for (NSInteger index { count == 0 ? 0 : 1 }; index <= count; ++index)
    {
        NSAppleEventDescriptor* const item { count == 0 ? list : [list descriptorAtIndex:index] };
        NSAppleEventDescriptor* const file { [item coerceToDescriptorType:typeFileURL] };
        if (file == nil)
            continue;
        NSString* const text { [[NSString alloc] initWithData:file.data encoding:NSUTF8StringEncoding] };
        NSURL* const url { text != nil ? [NSURL URLWithString:text] : nil };
        if (url == nil || url.isFileURL == NO || url.fileSystemRepresentation == nullptr)
            continue;
        paths.emplace_back(reinterpret_cast<const char8_t*>(url.fileSystemRepresentation));
    }
    if (paths.empty() == false && delegate_ != nullptr)
        delegate_->open_documents_from_system(paths);
}
@end

namespace {
    void show_argument_error(const std::u8string& error)
    {
        @autoreleasepool
        {
            [NSApplication sharedApplication];
            NSAlert* const alert { [[NSAlert alloc] init] };
            alert.alertStyle = NSAlertStyleCritical;
            alert.messageText = @"Gitman 명령줄 오류";
            NSString* const text { [[NSString alloc] initWithBytes:error.data() length:error.size() encoding:NSUTF8StringEncoding] };
            alert.informativeText = text != nil ? text : @"";
            [alert runModal];
        }
    }

    // 명령행 연결 등록·제거다 (REQ-016). 창 없이 수행하고 종료 코드로 성패를 알린다. 성공은 조용히 끝나고 실패만 알린다.
    [[nodiscard]] int run_file_association_command(const bool register_association)
    {
        const gitman::win32::file_association_outcome outcome {
            register_association ? gitman::win32::register_file_association(gitman::win32::current_executable_path()) : gitman::win32::unregister_file_association(),
        };
        if (outcome.succeeded)
            return 0;
        for (const gitman::diagnostic& value : outcome.diagnostics)
            show_argument_error(value.message);
        return 1;
    }

    // luil의 인자 목록에서 Launch Services가 옛 macOS에서 붙이던 프로세스 일련 번호(`-psn_0_12345`)를 뺀다.
    std::vector<std::u8string> application_arguments(const int argc, const char* const* const argv)
    {
        std::vector<std::u8string> arguments { luil::macos::command_line_arguments(argc, argv) };
        std::erase_if(arguments, [](const std::u8string& value) { return value.starts_with(u8"-psn_"); });
        return arguments;
    }
} // namespace

int main(const int argc, const char* const* const argv)
{
    const std::vector<std::u8string> arguments { application_arguments(argc, argv) };
    const gitman::application_options_result parsed_options { gitman::parse_application_options(arguments) };
    if (parsed_options.options.has_value() == false)
    {
        show_argument_error(parsed_options.error);
        return 2;
    }

    const gitman::application_options& options { *parsed_options.options };
    // 연결 등록·제거 모드는 창을 만들지 않는다.
    if (options.register_file_association || options.unregister_file_association)
        return run_file_association_command(options.register_file_association);

    // 기본 UI 글꼴은 luil의 macOS 기본(시스템 서체)이다. 한글은 시스템의 글꼴 대체가 Apple SD Gothic Neo로 그린다.
    // 창의 겉모습과 정책이다. 길이는 논리 픽셀(점)이다. 제목 막대는 시스템의 것이라 caption element는 자리를 차지하지 않고,
    // caption의 앱 단추는 제목 막대 오른쪽에 선다 (luil macOS host).
    luil::macos::application_config config {};
    config.title = gitman::ui::gitman_caption().title;
    config.initial_width = 1280;
    config.initial_height = 720;
    config.minimum_width = 480;
    config.minimum_height = 320;
    config.renderer = options.renderer;
    config.simulate_gpu_failure = options.simulate_direct3d_failure;
    config.smoke_test = options.smoke_test;
    config.accept_file_drop = true;

    // 앱의 세 조각이다. smoke 모드에서도 만든다 — driver가 드는 worker pool과 로그 writer thread는 잠깐 섰다가 소멸자에서
    // 정리된다 (Windows 판과 같다).
    gitman::win32::gitman_driver driver {};
    gitman::ui::gitman_policy policy {};
    gitman::win32::gitman_delegate delegate { driver, options.workspace_document_path };

    GitmanOpenDocumentsHandler* const open_handler { [[GitmanOpenDocumentsHandler alloc] initWithDelegate:&delegate] };
    id const launch_observer { [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationWillFinishLaunchingNotification
                                                                                  object:nil
                                                                                   queue:nil
                                                                              usingBlock:^(NSNotification*) {
                                                                                  [[NSAppleEventManager sharedAppleEventManager] setEventHandler:open_handler
                                                                                                                                     andSelector:@selector(handleOpenDocuments:withReplyEvent:)
                                                                                                                                   forEventClass:kCoreEventClass
                                                                                                                                      andEventID:kAEOpenDocuments];
                                                                              }] };

    luil::macos::application_environment environment {};
    environment.driver = &driver;
    environment.policy = &policy;
    environment.delegate = &delegate;

    // 창이 닫혀 종료가 끝날 때까지 여기서 돈다. 반환값이 프로세스 종료 코드다.
    const int exit_code { luil::macos::run_application(config, environment) };
    [[NSNotificationCenter defaultCenter] removeObserver:launch_observer];
    [[NSAppleEventManager sharedAppleEventManager] removeEventHandlerForEventClass:kCoreEventClass andEventID:kAEOpenDocuments];
    return exit_code;
}
