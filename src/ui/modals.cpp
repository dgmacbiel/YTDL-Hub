#include "ui/modals.hpp"
#include "ui/theme_tokens.hpp"

#include <bamboo/components/button/ButtonApi.hpp>

namespace ytdl::ui {

bamboo::Element build_modal_overlay(bamboo::Ui& ui, AppState& state) {
    if (state.modal.kind == ModalKind::None) {
        return {};
    }

    auto backdrop = bamboo::div()
        .absolute()
        .top(0.0f)
        .left(0.0f)
        .size_full()
        .allow_overlap(true)
        .index(100)
        .bg(palette::kBackdrop)
        .items_center()
        .justify_center();

    auto card = bamboo::col()
        .w(bamboo::px(500.0f))
        .p(22.0f)
        .gap(14.0f)
        .rounded(14.0f)
        .bg(palette::kBgSurface)
        .border(1.0f, palette::kBorderStrong)
        .shadow_md();

    if (state.modal.kind == ModalKind::VideoInPlaylist) {
        card.child(
            bamboo::text(state.t("modals.playlist_title"))
                .text_size(17.0f)
                .font_weight(bamboo::FontWeight::Bold)
                .text_color(palette::kFgPrimary)
                .text_selectable(false)
        );
        card.child(
            bamboo::text(state.modal.url)
                .text_size(12.0f)
                .text_color(palette::kFgMuted)
                .ellipsis()
        );

        bamboo::button::ButtonProps only_btn;
        only_btn.value = state.t("modals.playlist_only_video");
        only_btn.fit_content = true;
        only_btn.height = 36.0f;
        only_btn.size = 13.0f;
        only_btn.background = "#10B981";
        only_btn.border_color = "#10B981";
        only_btn.text_color = "#04130D";

        bamboo::button::ButtonProps full_btn;
        full_btn.value = state.t("modals.playlist_full");
        full_btn.fit_content = true;
        full_btn.height = 36.0f;
        full_btn.size = 13.0f;
        full_btn.background = "#1C2636";
        full_btn.border_color = "#334663";
        full_btn.text_color = "#F1F5F9";

        card.child(
            bamboo::row()
                .full_width()
                .justify_end()
                .gap(10.0f)
                .pt(6.0f)
                .child(bamboo::button::build(only_btn).on_click([&ui, &state]() {
                    state.resolve_playlist_modal(false, false);
                    ui.request_repaint();
                }))
                .child(bamboo::button::build(full_btn).on_click([&ui, &state]() {
                    state.resolve_playlist_modal(true, false);
                    ui.request_repaint();
                }))
        );

        if (state.modal.has_multiple_urls) {
            bamboo::button::ButtonProps only_all_btn = full_btn;
            only_all_btn.value = state.t("modals.playlist_only_video") + " (" + state.t("modals.apply_batch") + ")";
            only_all_btn.size = 11.5f;
            only_all_btn.height = 30.0f;

            bamboo::button::ButtonProps full_all_btn = full_btn;
            full_all_btn.value = state.t("modals.playlist_full") + " (" + state.t("modals.apply_batch") + ")";
            full_all_btn.size = 11.5f;
            full_all_btn.height = 30.0f;

            card.child(
                bamboo::row()
                    .full_width()
                    .justify_end()
                    .gap(8.0f)
                    .child(bamboo::button::build(only_all_btn).on_click([&ui, &state]() {
                        state.resolve_playlist_modal(false, true);
                        ui.request_repaint();
                    }))
                    .child(bamboo::button::build(full_all_btn).on_click([&ui, &state]() {
                        state.resolve_playlist_modal(true, true);
                        ui.request_repaint();
                    }))
            );
        }
    } else if (state.modal.kind == ModalKind::MissingAudio) {
        card.child(
            bamboo::text(state.t("modals.missing_audio_title"))
                .text_size(17.0f)
                .font_weight(bamboo::FontWeight::Bold)
                .text_color(palette::kAmber)
                .text_selectable(false)
        );
        card.child(
            bamboo::text(state.modal.title)
                .text_size(13.0f)
                .font_weight(bamboo::FontWeight::SemiBold)
                .text_color(palette::kFgPrimary)
                .ellipsis()
        );
        card.child(
            bamboo::text(state.i18n.tf("modals.missing_audio_body", {{"lang", state.i18n.active_meta().code}}))
                .text_size(13.0f)
                .text_color(palette::kFgSecondary)
                .text_selectable(false)
        );

        if (!state.modal.detected_languages.empty()) {
            std::string langs;
            for (std::size_t i = 0; i < state.modal.detected_languages.size(); ++i) {
                if (i > 0) langs += ", ";
                langs += state.modal.detected_languages[i];
            }
            card.child(
                bamboo::div()
                    .full_width()
                    .p(10.0f)
                    .rounded(8.0f)
                    .bg(palette::kBgInput)
                    .border(1.0f, palette::kBorder)
                    .child(
                        bamboo::text(state.t("modals.detected_langs") + ": " + langs)
                            .text_size(12.0f)
                            .text_color(palette::kSky)
                    )
            );
        }

        bamboo::button::ButtonProps orig_btn;
        orig_btn.value = state.t("modals.download_original");
        orig_btn.fit_content = true;
        orig_btn.height = 36.0f;
        orig_btn.size = 12.5f;
        orig_btn.background = "#F59E0B";
        orig_btn.border_color = "#F59E0B";
        orig_btn.text_color = "#1A1204";

        bamboo::button::ButtonProps all_btn;
        all_btn.value = state.t("modals.yes_to_all");
        all_btn.fit_content = true;
        all_btn.height = 36.0f;
        all_btn.size = 12.5f;
        all_btn.background = "#10B981";
        all_btn.border_color = "#10B981";
        all_btn.text_color = "#04130D";

        bamboo::button::ButtonProps skip_btn;
        skip_btn.value = state.t("modals.skip_item");
        skip_btn.fit_content = true;
        skip_btn.height = 36.0f;
        skip_btn.size = 12.5f;
        skip_btn.background = "#1C2636";
        skip_btn.border_color = "#EF4444";
        skip_btn.text_color = "#EF4444";

        card.child(
            bamboo::row()
                .full_width()
                .justify_end()
                .gap(8.0f)
                .pt(6.0f)
                .child(bamboo::button::build(orig_btn).on_click([&ui, &state]() {
                    state.resolve_missing_audio_modal(core::MissingAudioDecision::DownloadOriginal);
                    ui.request_repaint();
                }))
                .child(bamboo::button::build(all_btn).on_click([&ui, &state]() {
                    state.resolve_missing_audio_modal(core::MissingAudioDecision::DownloadOriginalForAll);
                    ui.request_repaint();
                }))
                .child(bamboo::button::build(skip_btn).on_click([&ui, &state]() {
                    state.resolve_missing_audio_modal(core::MissingAudioDecision::SkipItem);
                    ui.request_repaint();
                }))
        );
    } else if (state.modal.kind == ModalKind::ConfirmReplace) {
        card.child(
            bamboo::text(state.t("modals.replace_title"))
                .text_size(17.0f)
                .font_weight(bamboo::FontWeight::Bold)
                .text_color(palette::kFgPrimary)
                .text_selectable(false)
        );
        card.child(
            bamboo::text(state.modal.title)
                .text_size(13.0f)
                .font_weight(bamboo::FontWeight::SemiBold)
                .text_color(palette::kSky)
                .ellipsis()
        );
        card.child(
            bamboo::text(state.modal.detail + "\n" + state.t("modals.replace_body"))
                .text_size(12.5f)
                .text_color(palette::kFgSecondary)
                .text_selectable(false)
        );

        bamboo::button::ButtonProps yes_btn;
        yes_btn.value = "Substituir";
        yes_btn.fit_content = true;
        yes_btn.height = 36.0f;
        yes_btn.size = 13.0f;
        yes_btn.background = "#10B981";
        yes_btn.border_color = "#10B981";
        yes_btn.text_color = "#04130D";

        bamboo::button::ButtonProps no_btn;
        no_btn.value = "Manter existente";
        no_btn.fit_content = true;
        no_btn.height = 36.0f;
        no_btn.size = 13.0f;
        no_btn.background = "#1C2636";
        no_btn.border_color = "#334663";
        no_btn.text_color = "#F1F5F9";

        card.child(
            bamboo::row()
                .full_width()
                .justify_end()
                .gap(10.0f)
                .pt(6.0f)
                .child(bamboo::button::build(no_btn).on_click([&ui, &state]() {
                    state.resolve_replace_modal(false);
                    ui.request_repaint();
                }))
                .child(bamboo::button::build(yes_btn).on_click([&ui, &state]() {
                    state.resolve_replace_modal(true);
                    ui.request_repaint();
                }))
        );
    }

    backdrop.child(card);
    return backdrop;
}

} // namespace ytdl::ui
