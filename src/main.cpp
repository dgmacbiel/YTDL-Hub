#include "ui/app_state.hpp"
#include "ui/layout_sidebar.hpp"
#include "ui/modals.hpp"
#include "ui/theme_tokens.hpp"
#include "ui/view_downloads.hpp"
#include "ui/view_history.hpp"
#include "ui/view_logs.hpp"
#include "ui/view_settings.hpp"

#include <bamboo/bamboo.hpp>

#include <atomic>
#include <memory>

int main(int argc, char* argv[]) {
    auto state = std::make_shared<ytdl::ui::AppState>();
    state->init();

    // Se URLs ou arquivos .txt forem passados pela linha de comando, já adiciona à fila.
    if (argc > 1) {
        std::string combined;
        for (int i = 1; i < argc; ++i) {
            if (i > 1) combined.push_back(' ');
            combined += argv[i];
        }
        state->url_input = combined;
        state->add_urls_from_input();
    }

    bamboo::WindowOptions options;
    options.title = "YTDL-Hub";
    options.width = 1180;
    options.height = 740;
    options.size_limits.min_width = 920;
    options.size_limits.min_height = 600;
    options.app.app_id = "io.github.dgmacbiel.ytdl_hub";

    auto last_seen_revision = std::make_shared<uint64_t>(0);
    auto poll_armed = std::make_shared<bool>(false);

    return bamboo::App::run(options, ytdl::ui::palette::make_theme(), [state, last_seen_revision, poll_armed](bamboo::Ui& ui) -> bamboo::Element {
        // Mantém a UI sincronizada com progresso, logs e modais vindos da thread worker.
        if (!*poll_armed && (state->worker_running.load() || state->updating_ytdlp.load())) {
            *poll_armed = true;
            ui.schedule_after(0.12f, [&ui, state, last_seen_revision, poll_armed]() {
                *poll_armed = false;
                uint64_t rev = state->revision.load();
                if (rev != *last_seen_revision || state->worker_running.load() || state->updating_ytdlp.load()) {
                    *last_seen_revision = rev;
                    ui.request_repaint();
                }
            });
        }

        std::lock_guard<std::mutex> lock(state->mutex);
        *last_seen_revision = state->revision.load();

        auto shell = bamboo::row()
            .size_full()
            .bg(ytdl::ui::palette::kBgApp);

        shell.child(ytdl::ui::build_sidebar(ui, *state));

        switch (state->active_page) {
            case ytdl::ui::NavPage::Downloads:
                shell.child(ytdl::ui::build_downloads_view(ui, *state));
                break;
            case ytdl::ui::NavPage::History:
                shell.child(ytdl::ui::build_history_view(ui, *state));
                break;
            case ytdl::ui::NavPage::Settings:
                shell.child(ytdl::ui::build_settings_view(ui, *state));
                break;
            case ytdl::ui::NavPage::Logs:
                shell.child(ytdl::ui::build_logs_view(ui, *state));
                break;
        }

        if (state->modal.kind != ytdl::ui::ModalKind::None) {
            shell.child(ytdl::ui::build_modal_overlay(ui, *state));
        }

        return shell;
    });
}
