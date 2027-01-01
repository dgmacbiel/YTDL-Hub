#include "ui/view_settings.hpp"
#include "ui/theme_tokens.hpp"

#include "core/binary_locator.hpp"
#include "core/fs_utils.hpp"

#include <bamboo/components/button/ButtonApi.hpp>
#include <bamboo/components/input/InputApi.hpp>
#include <bamboo/components/select/SelectApi.hpp>
#include <bamboo/components/switch/SwitchApi.hpp>

namespace ytdl::ui {

namespace {

bamboo::Element setting_row(
    const std::string& title,
    const std::string& subtitle,
    bamboo::Element control
) {
    return bamboo::row()
        .full_width()
        .items_center()
        .justify_between()
        .gap(16.0f)
        .py(6.0f)
        .child(
            bamboo::col()
                .grow()
                .gap(2.0f)
                .child(
                    bamboo::text(title)
                        .text_size(13.5f)
                        .font_weight(bamboo::FontWeight::Medium)
                        .text_color(palette::kFgPrimary)
                        .text_selectable(false)
                )
                .when(!subtitle.empty(), [&](bamboo::Element& c) {
                    c.child(
                        bamboo::text(subtitle)
                            .text_size(11.5f)
                            .text_color(palette::kFgMuted)
                            .text_selectable(false)
                    );
                })
        )
        .child(std::move(control));
}

bamboo::Element section_card(const std::string& title, std::vector<bamboo::Element> rows) {
    auto card = bamboo::col()
        .full_width()
        .p(18.0f)
        .gap(12.0f)
        .rounded(12.0f)
        .bg(palette::kBgSurface)
        .border(1.0f, palette::kBorder);

    card.child(
        bamboo::text(title)
            .text_size(15.0f)
            .font_weight(bamboo::FontWeight::SemiBold)
            .text_color(palette::kFgPrimary)
            .text_selectable(false)
    );

    for (auto& r : rows) {
        card.child(std::move(r));
    }
    return card;
}

} // namespace

bamboo::Element build_settings_view(bamboo::Ui& ui, AppState& state) {
    auto root = bamboo::col()
        .grow()
        .h(bamboo::pct(100.0f))
        .p(24.0f)
        .gap(16.0f)
        .scroll_enabled(true)
        .scroll_key("settings_scroll");

    // Cabeçalho
    bamboo::button::ButtonProps save_btn;
    save_btn.value = "Salvar";
    save_btn.compact = true;
    save_btn.fit_content = true;
    save_btn.size = 12.5f;
    save_btn.background = "#10B981";
    save_btn.border_color = "#10B981";
    save_btn.text_color = "#04130D";

    root.child(
        bamboo::row()
            .full_width()
            .items_center()
            .justify_between()
            .child(
                bamboo::text(state.t("nav.settings"))
                    .text_size(22.0f)
                    .font_weight(bamboo::FontWeight::Bold)
                    .text_color(palette::kFgPrimary)
                    .text_selectable(false)
            )
            .child(bamboo::button::build(save_btn).on_click([&state]() {
                state.save_config();
            }))
    );

    // Card 1: Idioma e Áudio
    bamboo::select::SelectProps lang_sel;
    lang_sel.name = "settings_lang";
    lang_sel.width = 250.0f;
    lang_sel.height = 36.0f;
    lang_sel.text_size = 13.0f;
    lang_sel.background = "#0F1520";
    lang_sel.border_color = "#253247";
    lang_sel.value = (state.i18n.preference() == "system")
                         ? (state.t("sidebar.language_system") + " (" + state.i18n.active_meta().name + ")")
                         : state.i18n.active_meta().name;

    {
        bamboo::menu::MenuItem sys;
        sys.label = state.t("sidebar.language_system") + " (" + core::I18n::detect_system_locale() + ")";
        sys.value = "system";
        lang_sel.menu.items.push_back(sys);
        for (const auto& loc : state.i18n.available_locales()) {
            bamboo::menu::MenuItem it;
            it.label = loc.name + " (" + loc.code + ")";
            it.value = loc.code;
            lang_sel.menu.items.push_back(it);
        }
        lang_sel.on_change = [&ui, &state](std::string val) {
            state.set_language_preference(val);
            ui.request_repaint();
        };
    }

    bamboo::toggle::SwitchProps sync_sw;
    sync_sw.checked = state.sync_audio_with_language;
    sync_sw.on_change = [&ui, &state](bool checked) {
        state.sync_audio_with_language = checked;
        if (checked) {
            state.audio_pref = core::AudioPreference::PreferredLanguage;
        }
        state.save_config();
        ui.request_repaint();
    };

    bamboo::toggle::SwitchProps orig_sw;
    orig_sw.checked = (state.audio_pref == core::AudioPreference::Original);
    orig_sw.on_change = [&ui, &state](bool checked) {
        state.audio_pref = checked ? core::AudioPreference::Original
                                   : core::AudioPreference::PreferredLanguage;
        state.save_config();
        ui.request_repaint();
    };

    std::vector<bamboo::Element> lang_rows;
    lang_rows.push_back(setting_row(
        state.t("settings.ui_language"),
        "Por padrao usa o idioma do sistema operacional.",
        bamboo::select::build(ui, lang_sel)
    ));
    lang_rows.push_back(setting_row(
        state.t("settings.sync_audio_lang"),
        "Prioriza faixas de audio correspondentes ao idioma ativo (" + state.i18n.active_meta().code + ").",
        bamboo::toggle::build(sync_sw, ui)
    ));
    lang_rows.push_back(setting_row(
        state.t("audio.original"),
        "Ignora dublagens e baixa sempre a faixa original/padrao do video.",
        bamboo::toggle::build(orig_sw, ui)
    ));
    root.child(section_card(state.t("settings.section_lang_audio"), std::move(lang_rows)));

    // Card 2: Comportamento em Lote
    bamboo::select::SelectProps pl_sel;
    pl_sel.name = "settings_playlist_policy";
    pl_sel.width = 230.0f;
    pl_sel.height = 36.0f;
    pl_sel.text_size = 12.5f;
    pl_sel.background = "#0F1520";
    pl_sel.border_color = "#253247";
    pl_sel.value = (state.playlist_policy == core::PlaylistPolicy::Ask)
                       ? "Perguntar ao usuario"
                       : (state.playlist_policy == core::PlaylistPolicy::VideoOnly ? "Somente o video" : "Playlist inteira");
    pl_sel.menu.items = {
        bamboo::menu::MenuItem{"Perguntar ao usuario", "ask"},
        bamboo::menu::MenuItem{"Somente o video", "video"},
        bamboo::menu::MenuItem{"Playlist inteira", "playlist"}
    };
    pl_sel.on_change = [&ui, &state](std::string v) {
        if (v == "video") state.playlist_policy = core::PlaylistPolicy::VideoOnly;
        else if (v == "playlist") state.playlist_policy = core::PlaylistPolicy::FullPlaylist;
        else state.playlist_policy = core::PlaylistPolicy::Ask;
        state.save_config();
        ui.request_repaint();
    };

    bamboo::select::SelectProps miss_sel;
    miss_sel.name = "settings_missing_audio";
    miss_sel.width = 230.0f;
    miss_sel.height = 36.0f;
    miss_sel.text_size = 12.5f;
    miss_sel.background = "#0F1520";
    miss_sel.border_color = "#253247";
    miss_sel.value = (state.missing_audio_policy == core::MissingAudioPolicy::Ask)
                         ? "Perguntar / Confirmar"
                         : (state.missing_audio_policy == core::MissingAudioPolicy::AlwaysOriginal
                                ? "Baixar audio original"
                                : "Ignorar item");
    miss_sel.menu.items = {
        bamboo::menu::MenuItem{"Perguntar / Confirmar", "ask"},
        bamboo::menu::MenuItem{"Baixar audio original", "original"},
        bamboo::menu::MenuItem{"Ignorar item", "skip"}
    };
    miss_sel.on_change = [&ui, &state](std::string v) {
        if (v == "original") state.missing_audio_policy = core::MissingAudioPolicy::AlwaysOriginal;
        else if (v == "skip") state.missing_audio_policy = core::MissingAudioPolicy::AlwaysSkip;
        else state.missing_audio_policy = core::MissingAudioPolicy::Ask;
        state.save_config();
        ui.request_repaint();
    };

    bamboo::toggle::SwitchProps sub_sw;
    sub_sw.checked = state.create_collection_subfolder;
    sub_sw.on_change = [&ui, &state](bool checked) {
        state.create_collection_subfolder = checked;
        state.save_config();
        ui.request_repaint();
    };

    std::vector<bamboo::Element> batch_rows;
    batch_rows.push_back(setting_row(
        "Video dentro de playlist (watch?v=...&list=...)",
        "Define como agir quando uma URL aponta para um video dentro de uma playlist.",
        bamboo::select::build(ui, pl_sel)
    ));
    batch_rows.push_back(setting_row(
        "Audio no idioma preferido ausente",
        "Acao quando a faixa de audio no idioma preferido nao for encontrada.",
        bamboo::select::build(ui, miss_sel)
    ));
    batch_rows.push_back(setting_row(
        "Criar subpasta para playlists e canais",
        "Organiza colecoes automaticamente dentro da pasta de destino.",
        bamboo::toggle::build(sub_sw, ui)
    ));
    root.child(section_card(state.t("settings.section_batch"), std::move(batch_rows)));

    // Card 3: Pasta Padrão e Portabilidade
    bamboo::field::InputProps dir_input;
    dir_input.name = "settings_output_dir";
    dir_input.value = state.output_dir_input;
    dir_input.placeholder = core::default_downloads_dir().string();
    dir_input.width = 320.0f;
    dir_input.height = 36.0f;
    dir_input.size = 13.0f;
    dir_input.background = "#0F1520";
    dir_input.border_color = "#253247";
    dir_input.text_color = "#F1F5F9";

    bamboo::button::ButtonProps open_dir_btn;
    open_dir_btn.value = "Abrir";
    open_dir_btn.compact = true;
    open_dir_btn.fit_content = true;
    open_dir_btn.size = 12.0f;
    open_dir_btn.background = "#1C2636";
    open_dir_btn.border_color = "#334663";
    open_dir_btn.text_color = "#F1F5F9";

    auto dir_control = bamboo::row()
        .items_center()
        .gap(8.0f)
        .child(
            bamboo::field::build(dir_input).on_text_change([&state](const std::string& v) {
                state.output_dir_input = v;
            })
        )
        .child(bamboo::button::build(open_dir_btn).on_click([&state]() {
            state.open_folder(state.output_dir_input);
        }));

    std::vector<bamboo::Element> port_rows;
    port_rows.push_back(setting_row(
        "Pasta base de destino",
        "Diretorio onde videos, audios e subpastas de playlists serao salvos.",
        std::move(dir_control)
    ));
    port_rows.push_back(setting_row(
        "Cache portatil de binarios",
        core::BinaryLocator::portable_cache_bin_dir().string(),
        bamboo::div()
            .px(10.0f)
            .py(4.0f)
            .rounded(6.0f)
            .bg(palette::kEmeraldDim)
            .child(
                bamboo::text("Portatil")
                    .text_size(11.5f)
                    .font_weight(bamboo::FontWeight::SemiBold)
                    .text_color(palette::kEmerald)
                    .text_selectable(false)
            )
    ));
    root.child(section_card(state.t("settings.section_portable"), std::move(port_rows)));

    return root;
}

} // namespace ytdl::ui
