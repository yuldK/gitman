#include "application/app_commands.h"
#include "application/logic_controller.h"
#include "helpers/platform_test_support.h"
#include "helpers/ui_test_support.h"
#include "presentation/ui/discovery_dialog_element.h"
#include "presentation/ui/element_kinds.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using gitman::testing::as_intent;
    using gitman::testing::as_message;
    using gitman::testing::find;
    using gitman::testing::id_of;
    using gitman::testing::make_tree;
    // `C:\` 꼴로 적은 경로를 이 OS의 꼴로 옮긴다.
    using gitman::test::native_path;

    class recording_submitter final : public gitman::operation_submitter
    {
    public:
        [[nodiscard]] bool submit(gitman::operation_request request) override
        {
            requests.push_back(std::move(request));
            return true;
        }

        std::vector<gitman::operation_request> requests {};
    };

    gitman::discovery_candidate make_candidate(const std::u8string_view name, const gitman::repository_kind kind, const gitman::discovery_exclusion exclusion = gitman::discovery_exclusion::none)
    {
        gitman::discovery_candidate candidate {};
        candidate.directory_name = name;
        candidate.absolute_path = native_path(u8"C:\\work\\scan\\") + std::u8string { name };
        candidate.normalized_path = candidate.absolute_path;
        candidate.kind = kind;
        candidate.exclusion = exclusion;
        return candidate;
    }

    // 문서(활성 카드 alpha)와 열린 탐색 dialog까지 갖춘 controller다. 열자마자
    // 제출되는 query_local과 탐색 요청은 기록에 남는다.
    struct discovery_fixture
    {
        recording_submitter submitter {};
        gitman::logic_controller controller { submitter };
        std::uint64_t scan_operation_id { 0 };

        discovery_fixture()
        {
            controller.handle(gitman::window_metrics_intent { 800.0f, 600.0f, 1.0f });
            controller.handle(gitman::open_document_intent { native_path(u8"C:\\work\\p.version-list") });
            gitman::document_loaded_event loaded {};
            gitman::workspace_document document {};
            document.document_path = native_path(u8"C:\\work\\p.version-list");

            gitman::project_definition alpha {};
            alpha.id.value = u8"alpha";
            alpha.display_name = u8"alpha";
            alpha.path.original = native_path(u8"C:\\work\\alpha");
            alpha.path.normalized = alpha.path.original;
            document.projects.push_back(std::move(alpha));

            loaded.document = { std::move(document) };
            controller.handle(std::move(loaded));

            gitman::query_completed_event local {};
            local.id.value = u8"alpha";
            local.generation = 1;
            local.final_event = true;
            local.result.snapshot.project.value = u8"alpha";
            local.result.snapshot.kind = gitman::repository_kind::git;
            local.result.snapshot.availability = gitman::repository_availability::ready;
            controller.handle(std::move(local));
            submitter.requests.clear();

            controller.handle(gitman::begin_discovery_intent { native_path(u8"C:\\work\\scan") });
            REQUIRE(submitter.requests.size() == 1u);
            scan_operation_id = submitter.requests.front().operation_id;
        }

        void deliver_candidates(std::vector<gitman::discovery_candidate> candidates, const bool completed = true)
        {
            gitman::discovery_completed_event event {};
            event.operation_id = scan_operation_id;
            event.result.completed = completed;
            event.result.candidates = std::move(candidates);
            controller.handle(std::move(event));
        }
    };

    // element가 등록한 왼쪽 클릭 액션을 그 자리에서 실행한다 (상호작용 상태 기계를
    // 거치지 않고 "무엇을 내는가"만 본다).
    std::vector<luil::input_action> click(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        const luil::ui_action* const action { element->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        return (*action)({});
    }
} // namespace

TEST_CASE("Opening the discovery dialog submits a scan with the document copy", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    const gitman::operation_request& scan { fixture.submitter.requests.front() };
    REQUIRE(scan.kind == gitman::operation_kind::discover_projects);
    REQUIRE(scan.scan_root == native_path(u8"C:\\work\\scan"));
    REQUIRE(scan.document.has_value());
    REQUIRE(scan.document->projects.size() == 1u);

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog.has_value());
    REQUIRE(view->discovery_dialog->loading);
    REQUIRE(view->discovery_dialog->can_confirm == false);
}

TEST_CASE("The discovery dialog does not open without a document", "[logic][discovery-ui]")
{
    recording_submitter submitter {};
    gitman::logic_controller controller { submitter };
    controller.handle(gitman::begin_discovery_intent { native_path(u8"C:\\work\\scan") });

    REQUIRE(submitter.requests.empty());
    REQUIRE(controller.make_view_snapshot()->discovery_dialog.has_value() == false);
}

TEST_CASE("Delivered candidates check selectable rows by default and late results are discarded", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};

    gitman::discovery_completed_event late {};
    late.operation_id = fixture.scan_operation_id + 100u;
    fixture.controller.handle(std::move(late));
    REQUIRE(fixture.controller.make_view_snapshot()->discovery_dialog->loading);

    fixture.deliver_candidates({
        make_candidate(u8"repo-a", gitman::repository_kind::git),
        make_candidate(u8"plain", gitman::repository_kind::unknown, gitman::discovery_exclusion::not_a_repository),
        make_candidate(u8"repo-b", gitman::repository_kind::subversion),
    });

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog->loading == false);
    REQUIRE(view->discovery_dialog->rows.size() == 3u);
    REQUIRE(view->discovery_dialog->rows[0].checked);
    REQUIRE(view->discovery_dialog->rows[1].checked == false);
    REQUIRE(view->discovery_dialog->rows[2].checked);
    REQUIRE(view->discovery_dialog->can_confirm);
}

TEST_CASE("An incomplete scan keeps the dialog open with a Korean message", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({}, false);

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog.has_value());
    REQUIRE(view->discovery_dialog->message.empty() == false);
    REQUIRE(view->discovery_dialog->can_confirm == false);
}

TEST_CASE("Toggling flips only selectable candidates", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({
        make_candidate(u8"repo-a", gitman::repository_kind::git),
        make_candidate(u8"taken", gitman::repository_kind::git, gitman::discovery_exclusion::already_registered),
    });

    fixture.controller.handle(gitman::toggle_discovery_candidate_intent { 0 });
    fixture.controller.handle(gitman::toggle_discovery_candidate_intent { 1 });
    fixture.controller.handle(gitman::toggle_discovery_candidate_intent { 9 });

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog->rows[0].checked == false);
    REQUIRE(view->discovery_dialog->rows[1].checked == false);
    // 전부 해제되면 등록 버튼이 비활성이고 확인 intent도 등록을 만들지 않는다.
    REQUIRE(view->discovery_dialog->can_confirm == false);
    fixture.submitter.requests.clear();
    fixture.controller.handle(gitman::confirm_discovery_intent {});
    REQUIRE(fixture.submitter.requests.empty());
}

TEST_CASE("Confirming submits the selected candidates with the document and revision", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({
        make_candidate(u8"repo-a", gitman::repository_kind::git),
        make_candidate(u8"repo-b", gitman::repository_kind::git),
    });
    fixture.controller.handle(gitman::toggle_discovery_candidate_intent { 1 });
    fixture.submitter.requests.clear();

    fixture.controller.handle(gitman::confirm_discovery_intent {});
    REQUIRE(fixture.submitter.requests.size() == 1u);
    const gitman::operation_request& request { fixture.submitter.requests.front() };
    REQUIRE(request.kind == gitman::operation_kind::register_projects);
    REQUIRE(request.document.has_value());
    REQUIRE(request.discovery_selection.size() == 1u);
    REQUIRE(request.discovery_selection.front().directory_name == u8"repo-a");

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog->executing);
    REQUIRE(view->discovery_dialog->can_confirm == false);
}

TEST_CASE("Confirming while a document save is pending shows guidance instead of a conflict", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });

    // 경로 표시 토글이 문서 저장을 만든다. 그 저장이 끝나기 전의 등록 시도다.
    fixture.controller.handle(gitman::toggle_path_display_intent {});
    fixture.submitter.requests.clear();
    fixture.controller.handle(gitman::confirm_discovery_intent {});

    REQUIRE(fixture.submitter.requests.empty());
    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog->executing == false);
    REQUIRE(view->discovery_dialog->message.empty() == false);
}

TEST_CASE("A successful registration adopts the document and adds only the new cards", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });
    fixture.controller.handle(gitman::confirm_discovery_intent {});
    const std::uint64_t register_id { fixture.submitter.requests.back().operation_id };
    fixture.submitter.requests.clear();

    gitman::projects_registered_event event {};
    event.operation_id = register_id;
    gitman::workspace_document registered {};
    registered.document_path = native_path(u8"C:\\work\\p.version-list");
    gitman::project_definition alpha {};
    alpha.id.value = u8"alpha";
    alpha.path.original = native_path(u8"C:\\work\\alpha");
    alpha.path.normalized = alpha.path.original;
    registered.projects.push_back(std::move(alpha));
    gitman::project_definition added {};
    added.id.value = u8"repo-a";
    added.display_name = u8"repo-a";
    added.path.original = native_path(u8"C:\\work\\scan\\repo-a");
    added.path.normalized = added.path.original;
    registered.projects.push_back(std::move(added));
    event.document = { std::move(registered) };
    event.revision = { gitman::workspace_revision_token {} };
    fixture.controller.handle(std::move(event));

    // dialog는 닫히고 새 카드의 로컬 조회 하나만 제출된다. 기존 카드는 그대로다.
    REQUIRE(fixture.controller.make_view_snapshot()->discovery_dialog.has_value() == false);
    REQUIRE(fixture.submitter.requests.size() == 1u);
    REQUIRE(fixture.submitter.requests.front().kind == gitman::operation_kind::query_local);
    REQUIRE(fixture.submitter.requests.front().project.id.value == u8"repo-a");

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->cards.size() == 2u);
    // 기존 카드의 조회 결과가 보존된다 (install_document를 거치지 않는다).
    for (const gitman::card_view_model& card : view->cards)
        if (card.id.value == u8"alpha")
            REQUIRE(card.state != gitman::card_view_state::loading);
}

TEST_CASE("A failed registration keeps the dialog with the diagnostic message", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });
    fixture.controller.handle(gitman::confirm_discovery_intent {});
    const std::uint64_t register_id { fixture.submitter.requests.back().operation_id };

    gitman::projects_registered_event event {};
    event.operation_id = register_id;
    gitman::diagnostic value {};
    value.severity = gitman::diagnostic_severity::error;
    value.message = u8"다른 프로세스가 문서를 수정했습니다.";
    event.diagnostics.push_back(std::move(value));
    fixture.controller.handle(std::move(event));

    const auto view { fixture.controller.make_view_snapshot() };
    REQUIRE(view->discovery_dialog.has_value());
    REQUIRE(view->discovery_dialog->executing == false);
    REQUIRE(view->discovery_dialog->message == u8"다른 프로세스가 문서를 수정했습니다.");
    // 실패 후 그대로 다시 시도할 수 있다.
    REQUIRE(view->discovery_dialog->can_confirm);
}

TEST_CASE("Cancelling the dialog cancels a running scan", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    const gitman::process_cancellation_token token { fixture.submitter.requests.front().token };
    REQUIRE(token.cancelled() == false);

    fixture.controller.handle(gitman::cancel_discovery_dialog_intent {});
    REQUIRE(token.cancelled());
    REQUIRE(fixture.controller.make_view_snapshot()->discovery_dialog.has_value() == false);
}

TEST_CASE("The dialog refuses to close while a registration is executing", "[logic][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });
    fixture.controller.handle(gitman::confirm_discovery_intent {});

    fixture.controller.handle(gitman::cancel_discovery_dialog_intent {});
    REQUIRE(fixture.controller.make_view_snapshot()->discovery_dialog.has_value());
}

TEST_CASE("The discovery dialog elements register toggles and actions", "[ui][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({
        make_candidate(u8"repo-a", gitman::repository_kind::git),
        make_candidate(u8"taken", gitman::repository_kind::git, gitman::discovery_exclusion::already_registered),
    });
    const auto tree { make_tree(*fixture.controller.make_view_snapshot()) };

    REQUIRE(find(*tree, gitman::ui::kind_discovery_dialog) != nullptr);

    // 뼈대는 luil `modal_host_element`다 (설계 D2-A). host가 scrim·가운데 배치·초점
    // 가둠을 맡고 본체는 panel과 버튼만 그린다.
    REQUIRE(find(*tree, luil::ui_element_kind::modal_host, gitman::ui::dialog_owner_discovery) != nullptr);
    REQUIRE(tree->focus_trap() != nullptr);

    // 후보 행 클릭은 index를 담은 toggle intent다.
    const std::vector<luil::input_action> toggle { click(*tree, gitman::ui::discovery_dialog_item_id(0)) };
    const auto* const toggle_intent { as_intent<gitman::toggle_discovery_candidate_intent>(toggle) };
    REQUIRE(toggle_intent != nullptr);
    REQUIRE(toggle_intent->index == 0u);

    // 제외 후보 행은 비활성이다.
    const luil::ui_element* const excluded { tree->find(gitman::ui::discovery_dialog_item_id(1)) };
    REQUIRE(excluded != nullptr);
    REQUIRE(excluded->enabled() == false);

    // D1-B: 체크박스 행과 scrim은 Tab 자리가 아니고 버튼 줄만 자리다.
    REQUIRE(tree->find(gitman::ui::discovery_dialog_item_id(0))->tab_stop() == false);
    REQUIRE(find(*tree, gitman::ui::kind_discovery_dialog)->tab_stop() == false);
    REQUIRE(find(*tree, gitman::ui::kind_discovery_dialog_confirm)->tab_stop());

    const std::vector<luil::input_action> confirm { click(*tree, id_of(gitman::ui::kind_discovery_dialog_confirm)) };
    const gitman::logic_message* const confirm_message { as_message(confirm) };
    REQUIRE(confirm_message != nullptr);
    REQUIRE(std::holds_alternative<gitman::confirm_discovery_intent>(*confirm_message));

    // 등록 버튼이 Enter의 기본 자리다 (luil enter-default-design).
    REQUIRE(find(*tree, gitman::ui::kind_discovery_dialog_confirm)->default_button());
    REQUIRE(tree->default_button() == find(*tree, gitman::ui::kind_discovery_dialog_confirm));
}

TEST_CASE("Clicking the discovery scrim cancels the dialog", "[ui][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });
    const auto tree { make_tree(*fixture.controller.make_view_snapshot()) };

    // 배경 클릭은 이제 host의 scrim이 받는다. 본체에는 배경 액션이 없다.
    const std::vector<luil::input_action> outside { click(*tree, id_of(luil::ui_element_kind::modal_scrim, gitman::ui::dialog_owner_discovery)) };
    const gitman::logic_message* const outside_message { as_message(outside) };
    REQUIRE(outside_message != nullptr);
    REQUIRE(std::holds_alternative<gitman::cancel_discovery_dialog_intent>(*outside_message));
    REQUIRE(find(*tree, gitman::ui::kind_discovery_dialog)->action(luil::ui_trigger::left_click) == nullptr);
}

TEST_CASE("The toolbar discover button requests the folder picker only with a document", "[ui][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.controller.handle(gitman::cancel_discovery_dialog_intent {});
    const auto tree { make_tree(*fixture.controller.make_view_snapshot()) };
    const std::vector<luil::input_action> actions { click(*tree, id_of(gitman::ui::kind_toolbar_discover)) };
    const luil::app_ui_command* const command { gitman::testing::as_app_command(actions) };
    REQUIRE(command != nullptr);
    REQUIRE(gitman::parse_app_command(command->command) == gitman::app_command::show_discovery_folder_picker);
    // 폴더 선택은 문서가 있는 폴더에서 시작한다.
    REQUIRE(command->argument == native_path(u8"C:\\work"));

    gitman::view_snapshot empty {};
    empty.window_width = 800.0f;
    empty.window_height = 600.0f;
    empty.scale = 1.0f;
    const auto empty_tree { make_tree(empty) };
    const luil::ui_element* const button { find(*empty_tree, gitman::ui::kind_toolbar_discover) };
    REQUIRE(button != nullptr);
    REQUIRE(button->enabled() == false);
}

TEST_CASE("The discovery dialog shows a scrollbar only when the candidates overflow", "[ui][discovery-ui]")
{
    discovery_fixture fixture {};

    std::vector<gitman::discovery_candidate> candidates {};
    for (std::size_t index = 0; index < 30; ++index)
    {
        const std::string digits { std::to_string(index) };
        std::u8string name { u8"repo-" };
        name.append(digits.begin(), digits.end());
        candidates.push_back(make_candidate(name, gitman::repository_kind::git));
    }
    fixture.deliver_candidates(std::move(candidates));

    const auto tree { make_tree(*fixture.controller.make_view_snapshot()) };
    const luil::ui_element* const bar { find(*tree, gitman::ui::kind_scrollbar, gitman::ui::scrollbar_owner_discovery_dialog) };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->visible());

    // thumb 밖 track을 누르면 그 자리로 이동하는 스크롤 intent가 나간다 (막대 산술
    // 자체는 luil test의 몫이라 여기서는 어떤 intent인지만 본다).
    gitman::testing::interaction_harness harness { tree };
    const luil::rect_f track { bar->bounds() };
    const auto actions { harness.process(luil::pointer_pressed_event { track.x + track.width - 1.0f, track.y + track.height - 2.0f, luil::pointer_button::left, {} }) };
    const auto* const intent { as_intent<gitman::discovery_dialog_scroll_intent>(actions) };
    REQUIRE(intent != nullptr);
    REQUIRE(intent->delta > 0.0f);

    // 목록이 영역에 다 들어가면 막대가 보이지 않는다.
    discovery_fixture short_fixture {};
    short_fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });
    const auto short_tree { make_tree(*short_fixture.controller.make_view_snapshot()) };
    const luil::ui_element* const short_bar { find(*short_tree, gitman::ui::kind_scrollbar, gitman::ui::scrollbar_owner_discovery_dialog) };
    REQUIRE(short_bar != nullptr);
    REQUIRE(short_bar->visible() == false);
}

TEST_CASE("Escape closes the discovery dialog and the wheel scrolls its list", "[ui][discovery-ui]")
{
    discovery_fixture fixture {};
    fixture.deliver_candidates({ make_candidate(u8"repo-a", gitman::repository_kind::git) });
    gitman::testing::interaction_harness harness { make_tree(*fixture.controller.make_view_snapshot()) };

    // Esc는 host의 dismiss가 낸다 (설계 D2-A). 앱 policy의 dialog 사슬은 없다.
    const std::vector<luil::input_action> escape { harness.process(luil::key_pressed_event { luil::key_code::escape }) };
    const gitman::logic_message* const escape_message { as_message(escape) };
    REQUIRE(escape_message != nullptr);
    REQUIRE(std::holds_alternative<gitman::cancel_discovery_dialog_intent>(*escape_message));

    const std::vector<luil::input_action> wheel { harness.process(luil::mouse_wheel_event { 400.0f, 300.0f, -120.0f }) };
    const auto* const wheel_intent { as_intent<gitman::discovery_dialog_scroll_intent>(wheel) };
    REQUIRE(wheel_intent != nullptr);
    REQUIRE(wheel_intent->delta > 0.0f);
}

TEST_CASE("Assistive technology sets the discovery list scrollbar", "[function_buttons][s4][ui][discovery-ui]")
{
    discovery_fixture fixture {};
    std::vector<gitman::discovery_candidate> candidates {};
    for (std::size_t index = 0; index < 30; ++index)
    {
        const std::string digits { std::to_string(index) };
        std::u8string name { u8"repo-" };
        name.append(digits.begin(), digits.end());
        candidates.push_back(make_candidate(name, gitman::repository_kind::git));
    }
    fixture.deliver_candidates(std::move(candidates));

    const auto tree { make_tree(*fixture.controller.make_view_snapshot()) };
    const luil::ui_element* const bar { find(*tree, gitman::ui::kind_scrollbar, gitman::ui::scrollbar_owner_discovery_dialog) };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->visible());
    const float maximum { bar->accessibility().range->maximum };
    const std::vector<luil::input_action> actions { gitman::testing::set_scroll_value(*bar, 40.0f) };
    const auto* const intent { as_intent<gitman::discovery_dialog_scroll_intent>(actions) };
    REQUIRE(intent != nullptr);
    REQUIRE(intent->offset == std::optional<float> { 40.0f });

    fixture.controller.handle(*intent);
    fixture.controller.handle(*intent);
    REQUIRE(fixture.controller.make_view_snapshot()->discovery_dialog->scroll_offset == 40.0f);
    fixture.controller.handle(gitman::discovery_dialog_scroll_intent { 0.0f, 100000.0f });
    REQUIRE(fixture.controller.make_view_snapshot()->discovery_dialog->scroll_offset == maximum);
}
