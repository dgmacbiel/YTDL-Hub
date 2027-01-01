#include "ui/view_logs.hpp"
#include "ui/theme_tokens.hpp"

#include <bamboo/components/button/ButtonApi.hpp>

#include <sstream>

namespace ytdl::ui {

bamboo::Element build_logs_view(bamboo::Ui& ui, AppState& state) {
    auto root = bamboo::col()
        .grow()
        .h(bamboo::pct(100.0f))
        .p(24.0f)
        .gap(14.0f);

    bamboo::button::ButtonProps copy_btn;
    copy_btn.value = "Copiar Logs";
    copy_btn.compact = true;
    copy_btn.fit_content = true;
    copy_btn.size = 12.0f;
    copy_btn.background = "#161E2B";
    copy_btn.border_color = "#253247";
    copy_btn.text_color = "#F1F5F9";

    bamboo::button::ButtonProps clear_btn;
    clear_btn.value = "Limpar";
    clear_btn.compact = true;
    clear_btn.fit_content = true;
    clear_btn.size = 12.0f;
    clear_btn.background = "#161E2B";
    clear_btn.border_color = "#253247";
    clear_btn.text_color = "#94A3B8";

    root.child(
        bamboo::row()
            .full_width()
            .items_center()
            .justify_between()
            .child(
                bamboo::text(state.t("nav.logs"))
                    .text_size(22.0f)
                    .font_weight(bamboo::FontWeight::Bold)
                    .text_color(palette::kFgPrimary)
                    .text_selectable(false)
            )
            .child(
                bamboo::row()
                    .gap(8.0f)
                    .child(bamboo::button::build(copy_btn).on_click([&ui, &state]() {
                        std::ostringstream oss;
                        std::lock_guard<std::mutex> lock(state.mutex);
                        for (const auto& e : state.logs) {
                            oss << e.message << "\n";
                        }
                        ui.set_clipboard_text(oss.str());
                    }))
                    .child(bamboo::button::build(clear_btn).on_click([&ui, &state]() {
                        {
                            std::lock_guard<std::mutex> lock(state.mutex);
                            state.logs.clear();
                            ++state.revision;
                        }
                        ui.request_repaint();
                    }))
            )
    );

    auto body = bamboo::col()
        .full_width()
        .grow()
        .p(14.0f)
        .gap(4.0f)
        .rounded(10.0f)
        .bg(palette::kBgConsole)
        .border(1.0f, palette::kBorder)
        .scroll_enabled(true)
        .scroll_key("full_logs");

    for (const auto& entry : state.logs) {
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
                .text_size(12.0f)
                .text_color(color)
        );
    }

    root.child(body);
    return root;
}

} // namespace ytdl::ui
