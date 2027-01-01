#include "ui/view_downloads.hpp"
#include "ui/theme_tokens.hpp"

#include <bamboo/components/button/ButtonApi.hpp>
#include <bamboo/components/input/InputApi.hpp>

#include <algorithm>
#include <cmath>

namespace ytdl::ui {

namespace {

bamboo::Element badge(const std::string& label, bamboo::Color bg, bamboo::Color fg) {
    return bamboo::div()
        .px(8.0f)
        .py(3.0f)
        .rounded(6.0f)
        .bg(bg)
        .child(
            bamboo::text(label)
                .text_size(11.0f)
                .font_weight(bamboo::FontWeight::SemiBold)
                .text_color(fg)
                .text_selectable(false)
        );
}

bamboo::Element preset_pill(
    const std::string& label,
    bool active,
    std::function<void()> on_click
) {
    return bamboo::div()
        .px(11.0f)
        .py(6.0f)
        .rounded(8.0f)
        .bg(active ? palette::kEmeraldDim : palette::kBgSurface)
        .border(1.0f, active ? palette::kEmeraldBorder : palette::kBorder)
        .cursor(bamboo::Cursor::Hand)
        .on_click(std::move(on_click))
        .child(
            bamboo::text(label)
                .text_size(12.0f)
                .font_weight(active ? bamboo::FontWeight::SemiBold : bamboo::FontWeight::Medium)
                .text_color(active ? palette::kEmerald : palette::kFgSecondary)
                .text_selectable(false)
        );
}

bamboo::Element queue_card(bamboo::Ui& ui, AppState& state, const QueueItem& item) {
    std::string status_text = "EM FILA";
    bamboo::Color status_bg = palette::kSkyDim;
    bamboo::Color status_fg = palette::kSky;
    bamboo::Color bar_color = palette::kEmerald;

    switch (item.status) {
        case QueueStatus::Pending:
            status_text = "EM FILA";
            status_bg = palette::kBgSurfaceAlt;
            status_fg = palette::kFgSecondary;
            break;
        case QueueStatus::Probing:
            status_text = "ANALISANDO";
            status_bg = palette::kSkyDim;
            status_fg = palette::kSky;
            bar_color = palette::kSky;
            break;
        case QueueStatus::Downloading:
            status_text = item.stage.empty() ? "BAIXANDO" : ("BAIXANDO • " + item.stage);
            status_bg = palette::kEmeraldDim;
            status_fg = palette::kEmerald;
            break;
        case QueueStatus::Done:
            status_text = "CONCLUIDO";
            status_bg = palette::kEmeraldDim;
            status_fg = palette::kEmerald;
            break;
        case QueueStatus::Skipped:
            status_text = "PULADO";
            status_bg = palette::kAmberDim;
            status_fg = palette::kAmber;
            bar_color = palette::kAmber;
            break;
        case QueueStatus::Declined:
            status_text = "IGNORADO";
            status_bg = palette::kAmberDim;
            status_fg = palette::kAmber;
            bar_color = palette::kAmber;
            break;
        case QueueStatus::Failed:
            status_text = "ERRO";
            status_bg = palette::kRedDim;
            status_fg = palette::kRed;
            bar_color = palette::kRed;
            break;
    }

    float pct_clamped = static_cast<float>(std::clamp(item.progress, 0.0, 100.0));
    int pct_int = static_cast<int>(std::round(pct_clamped));

    auto card = bamboo::col()
        .full_width()
        .p(14.0f)
        .gap(10.0f)
        .rounded(10.0f)
        .bg(palette::kBgSurface)
        .border(1.0f, palette::kBorder);

    // Linha superior: título + status + ação
    auto top = bamboo::row()
        .full_width()
        .items_center()
        .justify_between()
        .gap(12.0f);

    top.child(
        bamboo::col()
            .grow()
            .gap(4.0f)
            .child(
                bamboo::text(item.title)
                    .text_size(14.0f)
                    .font_weight(bamboo::FontWeight::SemiBold)
                    .text_color(palette::kFgPrimary)
                    .ellipsis()
            )
            .child(
                bamboo::row()
                    .gap(6.0f)
                    .items_center()
                    .child(badge(state.mode_label(state.mode), palette::kBgSurfaceAlt, palette::kFgSecondary))
                    .child(badge(state.active_audio_label(), palette::kBgSurfaceAlt, palette::kFgSecondary))
                    .when(!item.detail.empty(), [&](bamboo::Element& r) {
                        r.child(badge(item.detail, palette::kRedDim, palette::kRed));
                    })
            )
    );

    auto actions = bamboo::row().items_center().gap(8.0f);
    actions.child(badge(status_text, status_bg, status_fg));

    if (!item.output_path.empty()) {
        bamboo::button::ButtonProps open_btn;
        open_btn.value = "Abrir Pasta";
        open_btn.compact = true;
        open_btn.fit_content = true;
        open_btn.size = 11.5f;
        open_btn.background = "#1C2636";
        open_btn.border_color = "#334663";
        open_btn.text_color = "#F1F5F9";
        auto out_path = item.output_path;
        actions.child(bamboo::button::build(open_btn).on_click([&state, out_path]() {
            state.open_folder(out_path);
        }));
    } else if (item.status != QueueStatus::Downloading && item.status != QueueStatus::Probing) {
        bamboo::button::ButtonProps rem_btn;
        rem_btn.value = "X";
        rem_btn.compact = true;
        rem_btn.width = 28.0f;
        rem_btn.size = 11.5f;
        rem_btn.background = "#1C2636";
        rem_btn.border_color = "#253247";
        rem_btn.text_color = "#94A3B8";
        int item_id = item.id;
        actions.child(bamboo::button::build(rem_btn).on_click([&ui, &state, item_id]() {
            state.remove_queue_item(item_id);
            ui.request_repaint();
        }));
    }

    top.child(actions);
    card.child(top);

    // Barra de progresso
    card.child(
        bamboo::row()
            .full_width()
            .items_center()
            .gap(10.0f)
            .child(
                bamboo::div()
                    .grow()
                    .h(bamboo::px(6.0f))
                    .rounded_full()
                    .bg(palette::kBgInput)
                    .child(
                        bamboo::div()
                            .w(bamboo::pct(pct_clamped))
                            .h(bamboo::pct(100.0f))
                            .rounded_full()
                            .bg(bar_color)
                    )
            )
            .child(
                bamboo::text(std::to_string(pct_int) + "%")
                    .w(bamboo::px(38.0f))
                    .text_size(11.5f)
                    .text_align(bamboo::TextAlign::End)
                    .text_color(palette::kFgMuted)
                    .text_selectable(false)
            )
    );

    return card;
}

bamboo::Element console_panel(bamboo::Ui& ui, AppState& state) {
    auto panel = bamboo::col()
        .full_width()
        .rounded(10.0f)
        .bg(palette::kBgConsole)
        .border(1.0f, palette::kBorder);

    std::string stats = "[OK: " + std::to_string(state.history_ok.size()) +
                        " | Pulados: " + std::to_string(state.history_skipped.size()) +
                        " | Erros: " + std::to_string(state.history_failed.size()) + "]";

    auto header = bamboo::row()
        .full_width()
        .px(12.0f)
        .py(8.0f)
        .items_center()
        .justify_between()
        .cursor(bamboo::Cursor::Hand)
        .on_click([&ui, &state]() {
            state.console_expanded = !state.console_expanded;
            ui.request_repaint();
        })
        .child(
            bamboo::row()
                .items_center()
                .gap(10.0f)
                .child(
                    bamboo::text("Console / Logs")
                        .text_size(12.5f)
                        .font_weight(bamboo::FontWeight::SemiBold)
                        .text_color(palette::kFgPrimary)
                        .text_selectable(false)
                )
                .child(
                    bamboo::text(stats)
                        .text_size(11.5f)
                        .text_color(palette::kFgMuted)
                        .text_selectable(false)
                )
        )
        .child(
            bamboo::text(state.console_expanded ? "Ocultar" : "Expandir")
                .text_size(11.5f)
                .text_color(palette::kFgSecondary)
                .text_selectable(false)
        );

    panel.child(header);

    if (state.console_expanded) {
        auto body = bamboo::col()
            .full_width()
            .h(bamboo::px(128.0f))
            .px(12.0f)
            .pb(10.0f)
            .gap(3.0f)
            .scroll_enabled(true)
            .scroll_key("downloads_console");

        std::size_t start = state.logs.size() > 40 ? state.logs.size() - 40 : 0;
        for (std::size_t i = start; i < state.logs.size(); ++i) {
            const auto& entry = state.logs[i];
            std::string prefix = "[INFO] ";
            bamboo::Color color = palette::kSky;
            switch (entry.level) {
                case core::LogLevel::Info:  prefix = "[INFO] ";  color = palette::kSky; break;
                case core::LogLevel::Ok:    prefix = "[OK]   ";  color = palette::kEmerald; break;
                case core::LogLevel::Warn:  prefix = "[AVISO] "; color = palette::kAmber; break;
                case core::LogLevel::Error: prefix = "[ERRO] ";  color = palette::kRed; break;
            }
            body.child(
                bamboo::text(prefix + entry.message)
                    .text_size(11.5f)
                    .text_color(color)
                    .ellipsis()
            );
        }
        panel.child(body);
    }

    return panel;
}

} // namespace

bamboo::Element build_downloads_view(bamboo::Ui& ui, AppState& state) {
    auto root = bamboo::col()
        .grow()
        .h(bamboo::pct(100.0f))
        .p(20.0f)
        .gap(14.0f);

    // 1) Quick Add bar
    bamboo::field::InputProps url_field;
    url_field.name = "quick_add_url_" + std::to_string(state.url_input_generation);
    url_field.value = state.url_input;
    url_field.placeholder = state.t("quick_add.placeholder");
    url_field.height = 40.0f;
    url_field.background = "#0F1520";
    url_field.border_color = "#253247";
    url_field.text_color = "#F1F5F9";
    url_field.placeholder_color = "#64748B";

    bamboo::button::ButtonProps import_btn;
    import_btn.value = state.t("quick_add.import_txt");
    import_btn.fit_content = true;
    import_btn.height = 40.0f;
    import_btn.size = 13.0f;
    import_btn.background = "#161E2B";
    import_btn.border_color = "#253247";
    import_btn.text_color = "#F1F5F9";

    bamboo::button::ButtonProps add_btn;
    add_btn.value = "+ " + state.t("quick_add.add_queue");
    add_btn.fit_content = true;
    add_btn.height = 40.0f;
    add_btn.size = 13.0f;
    add_btn.background = "#10B981";
    add_btn.border_color = "#10B981";
    add_btn.text_color = "#04130D";

    auto quick_add = bamboo::row()
        .full_width()
        .items_center()
        .gap(10.0f)
        .child(
            bamboo::field::build(url_field)
                .grow()
                .on_text_change([&state](const std::string& v) {
                    state.url_input = v;
                })
                .on_enter([&ui, &state]() {
                    state.add_urls_from_input();
                    ui.request_repaint();
                })
        )
        .child(
            bamboo::button::build(import_btn).on_click([&ui, &state]() {
                if (auto picked = ui.pick_file("Text files", "*.txt")) {
                    state.import_txt_file(*picked);
                    ui.request_repaint();
                }
            })
        )
        .child(
            bamboo::button::build(add_btn).on_click([&ui, &state]() {
                state.add_urls_from_input();
                ui.request_repaint();
            })
        );
    root.child(quick_add);

    // 2) Presets rápidos + controles da fila
    auto presets = bamboo::row()
        .full_width()
        .items_center()
        .justify_between()
        .gap(10.0f);

    auto left_pills = bamboo::row().items_center().gap(6.0f).wrap();
    left_pills.child(preset_pill("VP9", state.mode == core::DownloadMode::BestVP9, [&ui, &state]() {
        state.mode = core::DownloadMode::BestVP9;
        state.save_config();
        ui.request_repaint();
    }));
    left_pills.child(preset_pill("1080p H.264", state.mode == core::DownloadMode::Max1080H264, [&ui, &state]() {
        state.mode = core::DownloadMode::Max1080H264;
        state.save_config();
        ui.request_repaint();
    }));
    left_pills.child(preset_pill("MP3", state.mode == core::DownloadMode::AudioMp3, [&ui, &state]() {
        state.mode = core::DownloadMode::AudioMp3;
        state.save_config();
        ui.request_repaint();
    }));
    left_pills.child(preset_pill("Thumbs YT", state.mode == core::DownloadMode::YoutubeThumbnails, [&ui, &state]() {
        state.mode = core::DownloadMode::YoutubeThumbnails;
        state.save_config();
        ui.request_repaint();
    }));
    left_pills.child(preset_pill(
        "Audio: " + state.active_audio_label(),
        state.audio_pref == core::AudioPreference::PreferredLanguage,
        [&ui, &state]() {
            state.audio_pref = (state.audio_pref == core::AudioPreference::PreferredLanguage)
                                   ? core::AudioPreference::Original
                                   : core::AudioPreference::PreferredLanguage;
            state.save_config();
            ui.request_repaint();
        }
    ));

    bool running = state.worker_running.load();
    bamboo::button::ButtonProps start_btn;
    start_btn.value = running ? "Cancelar" : state.t("quick_add.start_all");
    start_btn.compact = true;
    start_btn.fit_content = true;
    start_btn.size = 12.5f;
    start_btn.background = running ? "#EF4444" : "#10B981";
    start_btn.border_color = running ? "#EF4444" : "#10B981";
    start_btn.text_color = running ? "#FFFFFF" : "#04130D";

    bamboo::button::ButtonProps clear_btn;
    clear_btn.value = state.t("quick_add.clear_done");
    clear_btn.compact = true;
    clear_btn.fit_content = true;
    clear_btn.size = 12.0f;
    clear_btn.background = "#161E2B";
    clear_btn.border_color = "#253247";
    clear_btn.text_color = "#94A3B8";

    auto right_actions = bamboo::row()
        .items_center()
        .gap(8.0f)
        .child(bamboo::button::build(start_btn).on_click([&ui, &state, running]() {
            if (running) state.cancel_queue();
            else state.start_queue();
            ui.request_repaint();
        }))
        .child(bamboo::button::build(clear_btn).on_click([&ui, &state]() {
            state.clear_completed();
            ui.request_repaint();
        }));

    presets.child(left_pills).child(right_actions);
    root.child(presets);

    // 3) Fila de downloads (área rolável)
    auto queue_list = bamboo::col()
        .full_width()
        .grow()
        .gap(10.0f)
        .scroll_enabled(true)
        .scroll_key("downloads_queue");

    if (state.queue.empty()) {
        queue_list.child(
            bamboo::col()
                .full_width()
                .py(48.0f)
                .items_center()
                .justify_center()
                .gap(8.0f)
                .rounded(12.0f)
                .bg(palette::kBgSurface)
                .border(1.0f, palette::kBorder)
                .child(
                    bamboo::text("Fila vazia")
                        .text_size(16.0f)
                        .font_weight(bamboo::FontWeight::SemiBold)
                        .text_color(palette::kFgPrimary)
                        .text_selectable(false)
                )
                .child(
                    bamboo::text("Cole uma ou mais URLs acima ou importe um arquivo .txt para começar.")
                        .text_size(13.0f)
                        .text_color(palette::kFgMuted)
                        .text_selectable(false)
                )
        );
    } else {
        for (const auto& item : state.queue) {
            queue_list.child(queue_card(ui, state, item));
        }
    }

    root.child(queue_list);

    // 4) Console retrátil
    root.child(console_panel(ui, state));

    return root;
}

} // namespace ytdl::ui
