#include "ui/layout_sidebar.hpp"
#include "ui/theme_tokens.hpp"

#include <bamboo/components/button/ButtonApi.hpp>
#include <bamboo/components/select/SelectApi.hpp>

namespace ytdl::ui {

namespace {

bamboo::Element nav_item(
    bamboo::Ui& ui,
    AppState& state,
    const std::string& label,
    NavPage target,
    int badge_count = 0
) {
    bool active = (state.active_page == target);
    auto row_el = bamboo::row()
        .full_width()
        .h(bamboo::px(38.0f))
        .px(12.0f)
        .items_center()
        .justify_between()
        .rounded(8.0f)
        .bg(active ? palette::kEmeraldDim : bamboo::colors::transparent)
        .border(active ? 1.0f : 0.0f, active ? palette::kEmeraldBorder : bamboo::colors::transparent)
        .cursor(bamboo::Cursor::Hand)
        .on_click([&ui, &state, target]() {
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                state.active_page = target;
                ++state.revision;
            }
            ui.request_repaint();
        });

    row_el.child(
        bamboo::text(label)
            .text_size(14.0f)
            .font_weight(active ? bamboo::FontWeight::SemiBold : bamboo::FontWeight::Medium)
            .text_color(active ? palette::kEmerald : palette::kFgSecondary)
            .text_selectable(false)
    );

    if (badge_count > 0) {
        row_el.child(
            bamboo::div()
                .px(7.0f)
                .py(2.0f)
                .rounded_full()
                .bg(active ? palette::kEmerald : palette::kBgSurfaceAlt)
                .child(
                    bamboo::text(std::to_string(badge_count))
                        .text_size(11.0f)
                        .font_weight(bamboo::FontWeight::SemiBold)
                        .text_color(active ? bamboo::rgb(0x04130D) : palette::kFgPrimary)
                        .text_selectable(false)
                )
        );
    }

    return row_el;
}

bamboo::Element binary_row(const core::BinaryInfo& info) {
    bamboo::Color dot = info.functional ? palette::kEmerald
                                        : (info.name == "deno" ? palette::kAmber : palette::kRed);
    std::string ver = info.functional
                          ? (!info.version.empty() ? info.version : "OK")
                          : "ausente";

    return bamboo::row()
        .full_width()
        .items_center()
        .justify_between()
        .py(2.0f)
        .child(
            bamboo::row()
                .items_center()
                .gap(8.0f)
                .child(bamboo::div().size(bamboo::px(7.0f), bamboo::px(7.0f)).rounded_full().bg(dot))
                .child(
                    bamboo::text(info.name)
                        .text_size(12.0f)
                        .text_color(palette::kFgSecondary)
                        .text_selectable(false)
                )
        )
        .child(
            bamboo::text(ver)
                .text_size(11.0f)
                .text_color(info.functional ? palette::kFgMuted : dot)
                .ellipsis()
                .text_selectable(false)
        );
}

} // namespace

bamboo::Element build_sidebar(bamboo::Ui& ui, AppState& state) {
    int queue_count = static_cast<int>(state.queue.size());
    int history_count = static_cast<int>(
        state.history_ok.size() + state.history_skipped.size() +
        state.history_declined.size() + state.history_failed.size()
    );

    // Seletor de idioma na barra lateral
    bamboo::select::SelectProps lang_sel;
    lang_sel.name = "sidebar_lang";
    lang_sel.width = 204.0f;
    lang_sel.height = 34.0f;
    lang_sel.text_size = 12.5f;
    lang_sel.background = "#161E2B";
    lang_sel.border_color = "#253247";

    std::string current_pref = state.i18n.preference();
    if (current_pref == "system") {
        lang_sel.value = state.t("sidebar.language_system") + " (" + state.i18n.active_meta().code + ")";
    } else {
        lang_sel.value = state.i18n.active_meta().name;
    }

    bamboo::menu::MenuItem sys_item;
    sys_item.label = state.t("sidebar.language_system") + " (" + core::I18n::detect_system_locale() + ")";
    sys_item.value = "system";
    lang_sel.menu.items.push_back(sys_item);

    for (const auto& loc : state.i18n.available_locales()) {
        bamboo::menu::MenuItem item;
        item.label = loc.name + " (" + loc.code + ")";
        item.value = loc.code;
        lang_sel.menu.items.push_back(item);
    }

    lang_sel.on_change = [&ui, &state](std::string selected) {
        state.set_language_preference(selected);
        ui.request_repaint();
    };

    bamboo::button::ButtonProps upd_btn;
    upd_btn.value = state.updating_ytdlp.load() ? "..." : state.t("sidebar.update_ytdlp");
    upd_btn.width = 204.0f;
    upd_btn.height = 32.0f;
    upd_btn.size = 12.0f;
    upd_btn.background = "#161E2B";
    upd_btn.border_color = "#253247";
    upd_btn.text_color = "#94A3B8";
    upd_btn.hover_background = "#1C2636";
    upd_btn.hover_text_color = "#F1F5F9";

    auto sidebar = bamboo::col()
        .w(bamboo::px(236.0f))
        .h(bamboo::pct(100.0f))
        .bg(palette::kBgSidebar)
        .border(1.0f, palette::kBorder)
        .p(16.0f)
        .gap(16.0f);

    // Cabeçalho da marca
    sidebar.child(
        bamboo::row()
            .items_center()
            .gap(10.0f)
            .pb(6.0f)
            .child(
                bamboo::div()
                    .size(bamboo::px(34.0f), bamboo::px(34.0f))
                    .rounded(9.0f)
                    .bg(palette::kEmeraldDim)
                    .border(1.0f, palette::kEmeraldBorder)
                    .items_center()
                    .justify_center()
                    .child(
                        bamboo::text("YH")
                            .text_size(14.0f)
                            .font_weight(bamboo::FontWeight::Bold)
                            .text_color(palette::kEmerald)
                            .text_selectable(false)
                    )
            )
            .child(
                bamboo::col()
                    .gap(2.0f)
                    .child(
                        bamboo::text("YTDL-Hub")
                            .text_size(16.0f)
                            .font_weight(bamboo::FontWeight::Bold)
                            .text_color(palette::kFgPrimary)
                            .text_selectable(false)
                    )
                    .child(
                        bamboo::text("v0.1.0 • BamboUI")
                            .text_size(11.0f)
                            .text_color(palette::kFgMuted)
                            .text_selectable(false)
                    )
            )
    );

    // Navegação
    sidebar.child(
        bamboo::col()
            .full_width()
            .gap(4.0f)
            .child(nav_item(ui, state, state.t("nav.downloads"), NavPage::Downloads, queue_count))
            .child(nav_item(ui, state, state.t("nav.history"), NavPage::History, history_count))
            .child(nav_item(ui, state, state.t("nav.settings"), NavPage::Settings))
            .child(nav_item(ui, state, state.t("nav.logs"), NavPage::Logs))
    );

    // Seletor de idioma rápido
    sidebar.child(
        bamboo::col()
            .full_width()
            .gap(6.0f)
            .pt(8.0f)
            .child(
                bamboo::text(state.t("settings.ui_language"))
                    .text_size(11.0f)
                    .font_weight(bamboo::FontWeight::SemiBold)
                    .text_color(palette::kFgMuted)
                    .text_selectable(false)
            )
            .child(bamboo::select::build(ui, lang_sel))
    );

    sidebar.child(bamboo::spacer());

    // Rodapé: Status dos binários + botão atualizar yt-dlp
    sidebar.child(
        bamboo::col()
            .full_width()
            .gap(6.0f)
            .pt(12.0f)
            .child(
                bamboo::text(state.t("sidebar.binaries_title"))
                    .text_size(11.0f)
                    .font_weight(bamboo::FontWeight::SemiBold)
                    .text_color(palette::kFgMuted)
                    .text_selectable(false)
            )
            .child(binary_row(state.deps.ytdlp))
            .child(binary_row(state.deps.ffmpeg))
            .child(binary_row(state.deps.ffprobe))
            .child(binary_row(state.deps.deno))
            .child(
                bamboo::div().pt(6.0f).child(
                    bamboo::button::build(upd_btn).on_click([&ui, &state]() {
                        state.update_ytdlp_async();
                        ui.request_repaint();
                    })
                )
            )
    );

    return sidebar;
}

} // namespace ytdl::ui
