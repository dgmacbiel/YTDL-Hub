#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ytdl::core {

struct LocaleMeta {
    std::string code;                          // ex: "pt-BR"
    std::string name;                          // ex: "Português (Brasil)"
    std::vector<std::string> audio_priority;   // ex: {"pt-br", "pt"}
    std::string audio_iso639_2;                // ex: "por"
    std::string audio_track_title;             // ex: "Português (Brasil)"
};

class I18n {
public:
    // Localiza a pasta locales/ (YTDL_HUB_LOCALES -> ao lado do exe -> ./locales).
    static std::filesystem::path locate_locales_dir();

    // Detecta o locale do sistema operacional (ex: "pt-BR", "en-US").
    static std::string detect_system_locale();

    // Carrega todos os arquivos *.json da pasta de locales e aplica "system".
    bool init(const std::filesystem::path& locales_dir = {});

    // Define o idioma: "system" ou código explícito (ex: "pt-BR", "en-US").
    bool set_language(std::string_view preference);

    // Retorna o texto traduzido para uma chave pontuada (ex: "nav.downloads").
    // Se não encontrada, retorna a própria chave.
    std::string t(std::string_view key) const;

    // Substitui placeholders simples como "{lang}" no texto traduzido.
    std::string tf(
        std::string_view key,
        const std::unordered_map<std::string, std::string>& vars
    ) const;

    const std::string& preference() const noexcept { return preference_; }
    const LocaleMeta& active_meta() const noexcept { return active_meta_; }
    const std::vector<LocaleMeta>& available_locales() const noexcept { return available_; }

private:
    bool load_locale_file(const std::filesystem::path& path);
    std::string resolve_locale_code(std::string_view requested) const;

    std::filesystem::path locales_dir_;
    std::string preference_ = "system";
    LocaleMeta active_meta_;
    std::unordered_map<std::string, std::string> strings_;
    std::vector<LocaleMeta> available_;
    std::unordered_map<std::string, std::filesystem::path> locale_files_;
};

} // namespace ytdl::core
