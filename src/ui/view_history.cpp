#include "ui/view_history.hpp"
#include "ui/theme_tokens.hpp"

#include <bamboo/components/button/ButtonApi.hpp>

namespace ytdl::ui {

namespace {

bamboo::Element stat_card(const std::string& label, std::size_t count, bamboo::Color accent) {
    return bamboo::col()
        .grow()
        .p(16.0f)
        .gap(6.0f)
        .rounded(10.0f)
        .bg(palette::kBgSurface)
        .border(1.0f, palette::kBorder)
        .child(
            bamboo::text(label)
                .text_size(12.0f)
                .text_color(palette::kFgMuted)
                .text_selectable(false)
        )
        .child(
            bamboo::text(std::to_string(count))
                .text_size(26.0f)
                .font_weight(bamboo::FontWeight::Bold)
                .text_color(accent)
                .text_selectable(false)
        );
}

bamboo::Element history_row(
    AppState& state,
    const core::ItemResult& item,
    const std::string& tag,
    bamboo::Color tag_bg,
    bamboo::Color tag_fg
) {
    auto r = bamboo::row()
        .full_width()
        .p(12.0f)
        .items_center()
        .justify_between()
        .gap(12.0f)
        .rounded(8.0f)
        .bg(palette::kBgSurface)
        .border(1.0f, palette::kBorder);

    r.child(
        bamboo::col()
            .grow()
            .gap(3.0f)
            .child(
                bamboo::text(item.title)
                    .text_size(13.5f)
                    .font_weight(bamboo::FontWeight::Medium)
                    .text_color(palette::kFgPrimary)
                    .ellipsis()
            )
            .when(!item.output_path.empty() || !item.detail.empty(), [&](bamboo::Element& c) {
                std::string sub = !item.output_path.empty() ? item.output_path.string() : item.detail;
                c.child(
                    bamboo::text(sub)
                        .text_size(11.5f)
                        .text_color(palette::kFgMuted)
                        .ellipsis()
                );
            })
    );

    auto right = bamboo::row().items_center().gap(8.0f);
    right.child(
        bamboo::div()
            .px(8.0f)
            .py(3.0f)
            .rounded(6.0f)
            .bg(tag_bg)
            .child(
                bamboo::text(tag)
                    .text_size(11.0f)
                    .font_weight(bamboo::FontWeight::SemiBold)
                    .text_color(tag_fg)
                    .text_selectable(false)
            )
    );

    if (!item.output_path.empty()) {
        bamboo::button::ButtonProps open_btn;
        open_btn.value = "Pasta";
        open_btn.compact = true;
        open_btn.fit_content = true;
        open_btn.size = 11.5f;
        open_btn.background = "#1C2636";
        open_btn.border_color = "#334663";
        open_btn.text_color = "#F1F5F9";
        auto p = item.output_path;
        right.child(bamboo::button::build(open_btn).on_click([&state, p]() {
            state.open_folder(p);
        }));
    }

    r.child(right);
    return r;
}

} // namespace

bamboo::Element build_history_view(bamboo::Ui& /*ui*/, AppState& state) {
    auto root = bamboo::col()
        .grow()
        .h(bamboo::pct(100.0f))
        .p(24.0f)
        .gap(16.0f);

    root.child(
        bamboo::text(state.t("nav.history"))
            .text_size(22.0f)
            .font_weight(bamboo::FontWeight::Bold)
            .text_color(palette::kFgPrimary)
            .text_selectable(false)
    );

    root.child(
        bamboo::row()
            .full_width()
            .gap(12.0f)
            .child(stat_card("Concluidos", state.history_ok.size(), palette::kEmerald))
            .child(stat_card("Pulados", state.history_skipped.size(), palette::kAmber))
            .child(stat_card("Ignorados", state.history_declined.size(), palette::kFgSecondary))
            .child(stat_card("Com erro", state.history_failed.size(), palette::kRed))
    );

    auto list = bamboo::col()
        .full_width()
        .grow()
        .gap(8.0f)
        .scroll_enabled(true)
        .scroll_key("history_list");

    for (const auto& item : state.history_ok) {
        list.child(history_row(state, item, "OK", palette::kEmeraldDim, palette::kEmerald));
    }
    for (const auto& item : state.history_skipped) {
        list.child(history_row(state, item, "PULADO", palette::kAmberDim, palette::kAmber));
    }
    for (const auto& item : state.history_declined) {
        list.child(history_row(state, item, "IGNORADO", palette::kBgSurfaceAlt, palette::kFgSecondary));
    }
    for (const auto& item : state.history_failed) {
        list.child(history_row(state, item, "ERRO", palette::kRedDim, palette::kRed));
    }

    if (state.history_ok.empty() && state.history_skipped.empty() &&
        state.history_declined.empty() && state.history_failed.empty()) {
        list.child(
            bamboo::div()
                .full_width()
                .py(40.0f)
                .items_center()
                .justify_center()
                .rounded(10.0f)
                .bg(palette::kBgSurface)
                .border(1.0f, palette::kBorder)
                .child(
                    bamboo::text("Nenhum download processado nesta sessao.")
                        .text_size(13.5f)
                        .text_color(palette::kFgMuted)
                        .text_selectable(false)
                )
        );
    }

    root.child(list);
    return root;
}

} // namespace ytdl::ui
