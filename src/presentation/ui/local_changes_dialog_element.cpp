#include "presentation/ui/local_changes_dialog_element.h"

#include "presentation/diff_presentation.h"
#include "presentation/list_metrics.h"
#include "presentation/ui/dialog_host.h"
#include "presentation/ui/element_kinds.h"
#include "presentation/ui/ui_actions.h"

#include "luil/ui/button_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/scrollbar_element.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gitman::ui {
    namespace {
        constexpr float dialog_padding { 14.0f };
        constexpr float action_button_width { 88.0f };
        constexpr float action_button_height { 28.0f };
        // panel 안 배치: 제목 아래 목록, 목록 아래 diff pane, 아래 닫기 버튼이다.
        constexpr float list_top_offset { 34.0f };
        constexpr float diff_gap { 10.0f };

        std::u8string item_owner_value(const std::size_t index)
        {
            std::u8string value { u8"local-change-" };
            std::size_t remaining { index };
            std::u8string digits {};
            do
            {
                digits.insert(digits.begin(), static_cast<char8_t>(u8'0' + remaining % 10));
                remaining /= 10;
            } while (remaining > 0);
            value += digits;
            return value;
        }

        // 변경 항목 한 행이다. 종류 배지, (미추적) 파일·폴더 아이콘, 말줄임 경로와
        // 오른쪽 끝의 외부 열기 아이콘 2개를 담는다.
        class change_row_element final : public ui_element
        {
        public:
            change_row_element(const std::size_t index, const local_change_row_view& row)
                : ui_element { local_changes_item_id(index) }
                , row_ { row }
            {
                set_action(ui_trigger::left_click, make_logic_click(select_local_change_intent { index }));
                // 목록 행은 Tab 자리가 아니다 (설계 D1-B). 행 안의 열기 아이콘도
                // 같이 뺀다 — 행마다 자리가 둘씩 늘면 Tab이 목록에 갇힌다.
                set_tab_stop(false);

                // 외부 열기는 UI thread 명령이다 (설계 L7). 경로를 인자로 싣는다.
                auto vscode {
                    std::make_unique<luil::button_element>(ui_element_id { kind_local_changes_open_vscode, item_owner_value(index) }, luil::button_config { .glyph = codicons::icon_file }),
                };
                vscode->set_tooltip(u8"VSCode에서 열기");
                vscode->set_action(ui_trigger::left_click, make_app_command_click(app_command::open_in_vscode, row.absolute_path));
                vscode->set_tab_stop(false);
                open_vscode_ = vscode.get();
                add_child(std::move(vscode));

                auto explorer {
                    std::make_unique<luil::button_element>(
                        ui_element_id { kind_local_changes_open_explorer, item_owner_value(index) }, luil::button_config { .glyph = codicons::icon_folder_opened }),
                };
#if defined(_WIN32)
                explorer->set_tooltip(u8"탐색기에서 열기");
#else
                explorer->set_tooltip(u8"Finder에서 보기");
#endif
                explorer->set_action(ui_trigger::left_click, make_app_command_click(app_command::open_in_explorer_select, row.absolute_path));
                explorer->set_tab_stop(false);
                open_explorer_ = explorer.get();
                add_child(std::move(explorer));
            }

            // 종류 배지와 경로를 화면 순서대로 읽힌다. 툴팁이 없어 접근 tree에서 접혔다.
            [[nodiscard]] access_info accessibility() const override
            {
                std::u8string name { row_.badge };
                if (name.empty() == false)
                    name += u8" ";
                name += row_.path;
                return { .role = access_role::list_item, .name = std::move(name), .selected = row_.selected };
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);

                // 열기 아이콘은 오른쪽 끝에서부터 [VSCode][탐색기] 순서로 나란하다.
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const float button { context.slot.height - 4.0f * scale };
                const float gap { 2.0f * scale };
                float right { context.slot.x + context.slot.width - 4.0f * scale };
                open_explorer_->arrange({ { right - button, context.slot.y + 2.0f * scale, button, button }, scale });
                right -= button + gap;
                open_vscode_->arrange({ { right - button, context.slot.y + 2.0f * scale, button, button }, scale });
                text_limit_ = right - button - 6.0f * scale;
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };

                // 고른 행 채움은 그대로 두고, hover·눌림 채움만 luil 공통 경로로 그린다.
                // 색이 primary_foreground 0.06에서 팔레트 button_hover_background(눌림은
                // button_pressed_background)로 바뀌는 것은 설계 L5가 받아들인 변화다.
                if (row_.selected)
                    context.canvas.drawRRect(SkRRect::MakeRectXY(body, 3.0f * scale, 3.0f * scale), solid_paint(with_alpha(context.palette.accent_soft, 0.18f)));
                else
                    draw_hover_fill(context, box, id(), interaction, enabled(), 3.0f);

                // 미추적 항목은 아직 저장소 밖의 파일이라 흐리게(비활성 느낌) 그린다.
                const float dim { row_.untracked ? 0.55f : 1.0f };
                const float inset { 6.0f * scale };

                // 배지는 고정 폭 상자로 그려 경로 시작 위치를 맞춘다. 미추적은 강조색
                // 대신 중립색이고, 파일/폴더 codicon을 배지 라벨 안(글자 앞)에 그린다.
                const ui_color badge_color { row_.untracked ? context.palette.primary_foreground : context.palette.warning_accent };
                const float badge_width { 74.0f * scale };
                const SkRect badge_box { SkRect::MakeXYWH(box.x + inset, box.y + 3.0f * scale, badge_width, box.height - 6.0f * scale) };
                context.canvas.drawRRect(SkRRect::MakeRectXY(badge_box, 3.0f * scale, 3.0f * scale), solid_paint(with_alpha(badge_color, 0.14f)));
                SkPaint badge_paint { solid_paint(badge_color) };
                badge_paint.setAlphaf(dim);
                float badge_text_left { badge_box.left() + 5.0f * scale };
                if (context.codicon_typeface != nullptr)
                {
                    const SkFont glyph_font { icon_font(context, 10.0f) };
                    draw_centered_glyph(context.canvas, row_.directory ? codicons::icon_folder : codicons::icon_file, { badge_text_left, box.y, 12.0f * scale, box.height }, glyph_font, badge_paint);
                    badge_text_left += 15.0f * scale;
                }
                draw_text_line(context, row_.badge, { badge_text_left, box.y, badge_box.right() - 5.0f * scale - badge_text_left, box.height }, badge_paint, { .size = 10.0f });

                const float path_left { box.x + inset + badge_width + 8.0f * scale };

                SkPaint foreground { solid_paint(row_.selected ? context.palette.accent_emphasis_foreground : context.palette.primary_foreground) };
                foreground.setAlphaf(dim);
                // 경로가 열기 아이콘과 겹치면 앞을 줄여 파일 이름(끝)을 남기고 아이콘은 유지한다 (설계 D6).
                draw_text_line(context, row_.path, { path_left, box.y, text_limit_ - path_left, box.height }, foreground, { .size = 11.5f, .elide = luil::text_elide::start });

                draw_children(context, interaction);
            }

        private:
            local_change_row_view row_ {};
            ui_element* open_vscode_ { nullptr };
            ui_element* open_explorer_ { nullptr };
            float text_limit_ { 0.0f };
        };

        // 하단 diff viewer다. 줄 첫 문자로 색을 정하고 보이는 범위만 그린다. 휠
        // 라우팅의 기준 영역이라 hit 대상이어야 한다.
        class diff_pane_element final : public ui_element
        {
        public:
            explicit diff_pane_element(const local_changes_dialog_view& dialog)
                : ui_element { ui_element_id { kind_local_changes_diff } }
                , dialog_ { &dialog }
            {
                // 휠 라우팅이 이 pane을 hit로 찾아야 해서 흡수를 스스로 건다 (배경 닫기
                // 흡수는 host가 본체에 걸어 준다).
                set_hit_opaque(true);
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context& context, const interaction_snapshot&) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
                context.canvas.drawRRect(SkRRect::MakeRectXY(body, 3.0f * scale, 3.0f * scale), solid_paint(with_alpha(context.palette.primary_foreground, 0.05f)));

                // diff는 열이 맞아야 읽히므로 코드 글꼴을 쓴다 (F1).
                const text_line_style code { .size = 11.0f, .face = luil::text_layout_face::code };
                const float inset { 7.0f * scale };
                const float line_height { layout_local_changes_diff_line_height() * scale };
                const float scroll { dialog_->diff_scroll * scale };

                context.canvas.save();
                context.canvas.clipRect(body);

                if (dialog_->diff_loading)
                {
                    SkPaint dim { solid_paint(context.palette.primary_foreground) };
                    dim.setAlphaf(0.6f);
                    draw_text_line(context, u8"diff를 조회하는 중입니다...", text_box_at_baseline(context, box.x + inset, box.y + 16.0f * scale, box.width - inset * 2.0f, code), dim, code);
                }
                else
                {
                    // 2-way: 가운데 구분선을 두고 왼쪽이 이전, 오른쪽이 이후다. 화면에
                    // 걸치는 행만 그린다.
                    const float divider { box.x + box.width / 2.0f };
                    const float left_text { box.x + inset };
                    const float left_width { divider - inset - left_text };
                    const float right_text { divider + inset };
                    const float right_width { box.x + box.width - inset - right_text };

                    const std::size_t first { static_cast<std::size_t>(std::max(0.0f, std::floor(scroll / line_height))) };
                    const std::size_t visible { static_cast<std::size_t>(box.height / line_height) + 2 };
                    for (std::size_t index = first; index < dialog_->diff_rows.size() && index < first + visible; ++index)
                    {
                        const two_way_diff_row& row { dialog_->diff_rows[index] };
                        const float top { box.y + 4.0f * scale + static_cast<float>(index) * line_height - scroll };

                        if (row.heading)
                        {
                            SkPaint heading_paint { solid_paint(context.palette.primary_foreground) };
                            heading_paint.setAlphaf(0.55f);
                            draw_text_line(context, row.left, { left_text, top, box.width - inset * 2.0f, line_height }, heading_paint, code);
                            continue;
                        }

                        if (row.changed)
                        {
                            // 변경 행은 좌우 반 칸에 옅은 배경을 깔아 쌍을 보여 준다.
                            if (row.has_left)
                                context.canvas.drawRect(SkRect::MakeXYWH(box.x, top, divider - box.x, line_height), solid_paint(with_alpha(context.palette.error_accent, 0.12f)));
                            if (row.has_right)
                                context.canvas.drawRect(SkRect::MakeXYWH(divider, top, box.x + box.width - divider, line_height), solid_paint(with_alpha(context.palette.accent_soft, 0.12f)));
                        }

                        if (row.has_left)
                        {
                            SkPaint left_paint { row.changed ? solid_paint(context.palette.error_accent) : solid_paint(context.palette.primary_foreground) };
                            if (row.changed == false)
                                left_paint.setAlphaf(0.85f);
                            draw_text_line(context, row.left, { left_text, top, left_width, line_height }, left_paint, code);
                        }
                        if (row.has_right)
                        {
                            SkPaint right_paint { row.changed ? solid_paint(context.palette.accent_emphasis_foreground) : solid_paint(context.palette.primary_foreground) };
                            if (row.changed == false)
                                right_paint.setAlphaf(0.85f);
                            draw_text_line(context, row.right, { right_text, top, right_width, line_height }, right_paint, code);
                        }
                    }

                    // 가운데 구분선이다. 행 배경 위에 그린다.
                    SkPaint divider_paint { solid_paint(with_alpha(context.palette.primary_foreground, 0.2f)) };
                    context.canvas.drawRect(SkRect::MakeXYWH(divider, box.y, 1.0f * scale, box.height), divider_paint);

                    if (dialog_->diff_notice.empty() == false)
                    {
                        // 안내는 pane 아래쪽에 고정해 스크롤과 무관하게 보인다.
                        const SkRect notice_box { SkRect::MakeXYWH(box.x, box.y + box.height - 20.0f * scale, box.width, 20.0f * scale) };
                        context.canvas.drawRect(notice_box, solid_paint(with_alpha(context.palette.warning_accent, 0.15f)));
                        draw_text_line(context, dialog_->diff_notice, { box.x + inset, notice_box.top(), box.width - inset * 2.0f, notice_box.height() }, solid_paint(context.palette.warning_accent), code);
                    }
                }
                context.canvas.restore();

                SkPaint border { solid_paint(with_alpha(context.palette.primary_foreground, 0.2f)) };
                border.setStyle(SkPaint::kStroke_Style);
                border.setStrokeWidth(1.0f * scale);
                context.canvas.drawRRect(SkRRect::MakeRectXY(body, 3.0f * scale, 3.0f * scale), border);
            }

        private:
            const local_changes_dialog_view* dialog_ { nullptr };
        };

        // panel이다. 제목·목록 안내·메시지를 그린다. 목록 행과 diff pane, 버튼은
        // dialog가 직접 배치한다.
        class local_changes_panel_element final : public ui_element
        {
        public:
            explicit local_changes_panel_element(const local_changes_dialog_view& dialog)
                : ui_element { ui_element_id { kind_local_changes_dialog_panel } }
                , title_ { dialog.title }
                , loading_ { dialog.loading }
                , empty_ { dialog.rows.empty() }
                , message_ { dialog.message }
            {
                // 흡수는 host가 content(본체)에 건다 — panel이 다시 걸 필요가 없다.
            }

            void adopt(std::unique_ptr<ui_element> child)
            {
                add_child(std::move(child));
            }

            // 목록 영역이다. dialog가 배치 시점에 채우고 draw가 clip에 쓴다.
            rect_f list_area {};

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
                const float radius { 5.0f * scale };
                context.canvas.drawRRect(SkRRect::MakeRectXY(body, radius, radius), solid_paint(context.palette.surface_background));
                SkPaint border { solid_paint(with_alpha(context.palette.primary_foreground, 0.25f)) };
                border.setStyle(SkPaint::kStroke_Style);
                border.setStrokeWidth(1.0f * scale);
                context.canvas.drawRRect(SkRRect::MakeRectXY(body, radius, radius), border);

                const float padding { dialog_padding * scale };
                const std::u8string heading { std::u8string { u8"로컬 변경 - " } + title_ };
                draw_text_line(context, heading, text_box_at_baseline(context, box.x + padding, box.y + padding + 11.0f * scale, box.width - padding * 2.0f, { .size = 13.0f }),
                    solid_paint(context.palette.primary_foreground), { .size = 13.0f });

                if (loading_ || empty_)
                {
                    SkPaint dim { solid_paint(context.palette.primary_foreground) };
                    dim.setAlphaf(0.6f);
                    const std::u8string_view note { loading_ ? std::u8string_view { u8"로컬 변경을 조회하는 중입니다..." } : std::u8string_view { u8"표시할 로컬 변경이 없습니다." } };
                    draw_text_line(context, note, text_box_at_baseline(context, list_area.x, list_area.y + 16.0f * scale, list_area.width, { .size = 11.0f }), dim, { .size = 11.0f });
                }

                // 목록 행을 자기 영역으로 잘라 그린다. 행은 자식이라 함께 그려진다.
                context.canvas.save();
                context.canvas.clipRect(SkRect::MakeXYWH(list_area.x, list_area.y, list_area.width, list_area.height));
                draw_children(context, interaction);
                context.canvas.restore();

                if (message_.empty() == false && loading_ == false)
                {
                    // 목록 바로 아래 한 줄이다. 빈 목록 안내와 겹치지 않는 위치다.
                    const float message_top { list_area.y + list_area.height + 2.0f * scale };
                    draw_text_line(context, message_, text_box_at_baseline(context, box.x + padding, message_top - 14.0f * scale, box.width - padding * 2.0f, { .size = 11.0f }),
                        solid_paint(context.palette.warning_accent), { .size = 11.0f });
                }
            }

        private:
            std::u8string title_ {};
            bool loading_ { false };
            bool empty_ { false };
            std::u8string message_ {};
        };
    } // namespace

    ui_element_id local_changes_item_id(const std::size_t index)
    {
        return ui_element_id { kind_local_changes_item, item_owner_value(index) };
    }

    local_changes_dialog_element::local_changes_dialog_element(local_changes_dialog_view dialog)
        : ui_element { ui_element_id { kind_local_changes_dialog } }
        , dialog_ { std::move(dialog) }
    {
        // 배경 클릭(닫기)은 host의 scrim이 맡는다 — `make_local_changes_dialog`의 outside다.
        // 본체 자체는 Tab 자리가 아니다 (설계 D1-B). 키보드 닫기는 host의 Esc다.
        set_tab_stop(false);

        auto panel { std::make_unique<local_changes_panel_element>(dialog_) };
        for (std::size_t index = 0; index < dialog_.rows.size(); ++index)
            panel->adopt(std::make_unique<change_row_element>(index, dialog_.rows[index]));
        panel_ = panel.get();
        add_child(std::move(panel));

        auto diff { std::make_unique<diff_pane_element>(dialog_) };
        diff_ = diff.get();
        add_child(std::move(diff));

        auto close {
            std::make_unique<luil::text_button_element>(ui_element_id { kind_local_changes_dialog_close, dialog_.card.value },
                luil::text_button_config { .text = std::u8string { u8"닫기" }, .visual = luil::text_button_visual::accent }),
        };
        close->set_action(ui_trigger::left_click, make_logic_click(cancel_local_changes_dialog_intent {}));
        close_ = close.get();
        add_child(std::move(close));

        // 목록·diff 각각의 시각적 스크롤 막대다. 내용이 넘칠 때만 보인다. 길이는
        // 전부 논리 픽셀이고 배율은 막대가 곱한다 (설계 L5).
        const float list_content { static_cast<float>(dialog_.rows.size()) * layout_local_changes_row_height() };
        auto list_bar {
            std::make_unique<luil::scrollbar_element>(ui_element_id { kind_scrollbar, std::u8string { scrollbar_owner_local_changes_list } },
                luil::scrollbar_config {
                    .scroll = [](const float delta) -> input_action { return make_logic_action(local_changes_scroll_intent { delta }); },
                    .scroll_to = [](const float offset) -> input_action { return make_logic_action(local_changes_scroll_intent { 0.0f, offset }); },
                    .content_height = list_content,
                    .viewport_height = layout_local_changes_list_height,
                    .scroll_offset = dialog_.list_scroll,
                }),
        };
        // 목록에 딸린 막대는 Tab 자리가 아니다 (luil list_element와 같은 관례, D1-B).
        list_bar->set_tab_stop(false);
        // 막대도 이름이 있어야 보조 기술이 어느 목록의 막대인지 읽는다 (S4).
        list_bar->set_access_name(std::u8string { scrollbar_access_name(list_bar->id().owner) });
        list_bar->set_visible(list_content > layout_local_changes_list_height);
        list_scrollbar_ = list_bar.get();
        add_child(std::move(list_bar));

        const float diff_content { static_cast<float>(dialog_.diff_rows.size()) * layout_local_changes_diff_line_height() };
        auto diff_bar {
            std::make_unique<luil::scrollbar_element>(ui_element_id { kind_scrollbar, std::u8string { scrollbar_owner_local_changes_diff } },
                luil::scrollbar_config {
                    .scroll = [](const float delta) -> input_action { return make_logic_action(local_changes_diff_scroll_intent { delta }); },
                    .scroll_to = [](const float offset) -> input_action { return make_logic_action(local_changes_diff_scroll_intent { 0.0f, offset }); },
                    .content_height = diff_content,
                    .viewport_height = layout_local_changes_diff_height,
                    .scroll_offset = dialog_.diff_scroll,
                }),
        };
        // 목록에 딸린 막대는 Tab 자리가 아니다 (luil list_element와 같은 관례, D1-B).
        diff_bar->set_tab_stop(false);
        // 막대도 이름이 있어야 보조 기술이 어느 목록의 막대인지 읽는다 (S4).
        diff_bar->set_access_name(std::u8string { scrollbar_access_name(diff_bar->id().owner) });
        diff_bar->set_visible(diff_content > layout_local_changes_diff_height);
        diff_scrollbar_ = diff_bar.get();
        add_child(std::move(diff_bar));
    }

    void local_changes_dialog_element::arrange(const arrange_context& context)
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        set_bounds(context.slot);

        // host가 창 가운데에 놓아 준 panel 상자를 그대로 받는다 (설계 D2-A).
        const float left { context.slot.x };
        const float top { context.slot.y };
        const float width { context.slot.width };
        const float height { context.slot.height };
        panel_->arrange({ { left, top, width, height }, scale });

        const float padding { dialog_padding * scale };
        auto* const panel { static_cast<local_changes_panel_element*>(panel_) };
        panel->list_area = { left + padding, top + list_top_offset * scale, width - padding * 2.0f, layout_local_changes_list_height * scale };

        const float row_height { layout_local_changes_row_height() * scale };
        // 스크롤 막대가 보이면 행을 그만큼 좁혀 열기 아이콘과 겹치지 않게 한다.
        const float scrollbar_reserved { list_scrollbar_->visible() ? layout_scrollbar_hit_width * scale : 0.0f };
        const std::span<const std::unique_ptr<ui_element>> rows { panel_->children() };
        for (std::size_t index = 0; index < rows.size(); ++index)
        {
            const float row_top { panel->list_area.y + static_cast<float>(index) * row_height - dialog_.list_scroll * scale };
            const bool inside { row_top + row_height > panel->list_area.y && row_top < panel->list_area.y + panel->list_area.height };
            rows[index]->set_visible(inside);
            rows[index]->arrange({ { panel->list_area.x, row_top, panel->list_area.width - scrollbar_reserved, row_height }, scale });
        }

        // diff pane은 목록 아래 남는 공간을 채운다.
        const float diff_top { panel->list_area.y + panel->list_area.height + diff_gap * scale };
        const rect_f diff_area { left + padding, diff_top, width - padding * 2.0f, layout_local_changes_diff_height * scale };
        diff_->arrange({ diff_area, scale });

        const float button_width { action_button_width * scale };
        const float button_height { action_button_height * scale };
        close_->arrange({ { left + width - padding - button_width, top + height - padding - button_height, button_width, button_height }, scale });

        // 스크롤 막대는 각 영역의 오른쪽 안쪽 세로 띠다.
        const float bar_width { layout_scrollbar_hit_width * scale };
        list_scrollbar_->arrange({ { panel->list_area.x + panel->list_area.width - bar_width, panel->list_area.y, bar_width, panel->list_area.height }, scale });
        diff_scrollbar_->arrange({ { diff_area.x + diff_area.width - bar_width, diff_area.y, bar_width, diff_area.height }, scale });
    }

    void local_changes_dialog_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        // 화면 전체를 덮는 scrim은 host가 그린다 (팔레트 `content_shadow`).
        draw_children(context, interaction);
    }

    std::unique_ptr<luil::modal_host_element> make_local_changes_dialog(const local_changes_dialog_view& view, const float window_width, const float window_height)
    {
        // 예전 arrange의 clamp 규칙 그대로다 — 창보다 크면 창 크기까지 줄인다.
        float width { layout_local_changes_dialog_width };
        float height { layout_local_changes_dialog_height };
        if (width > window_width)
            width = window_width;
        if (height > window_height)
            height = window_height;

        dialog_host_spec spec {};
        spec.owner = std::u8string { dialog_owner_local_changes };
        spec.name = std::u8string { u8"로컬 변경 - " } + view.title;
        spec.content_width = width;
        spec.content_height = height;
        // 배경 클릭도 Esc도 닫기다 (예전 overlay의 left_click과 policy 사슬을 옮긴 것).
        spec.outside = make_logic_click(cancel_local_changes_dialog_intent {});
        spec.dismiss = make_logic_click(cancel_local_changes_dialog_intent {});
        return make_dialog_host(std::move(spec), std::make_unique<local_changes_dialog_element>(view));
    }
} // namespace gitman::ui
