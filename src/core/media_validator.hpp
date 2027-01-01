#pragma once

#include "core/i18n.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace ytdl::core {

enum class ValidationRequirement {
    HasAudio,
    HasVideo,
    HasVideoAndAudio
};

enum class OutputMediaType {
    Audio,
    Video
};

enum class ExistingFileStatus {
    Valid,             // Mesmo item e streams/idioma válidos -> pular
    SameOriginInvalid, // Mesmo item, mas sem streams/idioma válidos -> pode substituir
    Collision          // Outro arquivo / outra origem -> preservar e usar sufixo [token]
};

struct SourceIdentity {
    std::string item_id;
    std::string url;
    std::string extractor;
};

struct DestinationResolution {
    enum class Action {
        Proceed,
        SkipExisting,
        Error
    };

    Action action = Action::Error;
    std::filesystem::path final_path;
    std::string warning;
    std::string error;
};

// Callback opcional chamado quando já existe um arquivo da mesma origem que precisa
// ser refeito/substituído. Retornar true permite substituir; false mantém o atual.
using ReplaceConfirmCallback = std::function<bool(const std::filesystem::path& existing_path, const std::string& reason)>;

class MediaValidator {
public:
    explicit MediaValidator(std::filesystem::path ffprobe_path);

    static ValidationRequirement requirement_for(OutputMediaType media_type);
    static bool is_generated_sidecar(const std::filesystem::path& candidate);

    // Executa ffprobe com cache por assinatura (tamanho + mtime) do arquivo.
    std::optional<nlohmann::json> probe_file(const std::filesystem::path& file);

    // Valida se o arquivo possui os streams exigidos.
    bool validate_media(const std::filesystem::path& file, ValidationRequirement requirement);

    // Classifica um arquivo existente em Valid, SameOriginInvalid ou Collision.
    // Se required_locale for informado, verifica também se o áudio corresponde ao idioma exigido.
    ExistingFileStatus classify_existing(
        const std::filesystem::path& file,
        ValidationRequirement requirement,
        const SourceIdentity& expected,
        const LocaleMeta* required_locale = nullptr
    );

    // Procura entre <prefix>.* um arquivo que não seja sidecar e satisfaça o requisito.
    std::optional<std::filesystem::path> find_generated_file(
        const std::filesystem::path& prefix,
        ValidationRequirement requirement
    );

    // Procura thumbnail existente (<base_path>.{jpg,jpeg,png,webp,avif}) válida.
    std::optional<std::filesystem::path> find_existing_thumbnail(const std::filesystem::path& base_path);

    // Procura thumbnail gerada pelo yt-dlp (<prefix>.*).
    std::optional<std::filesystem::path> find_generated_thumbnail(const std::filesystem::path& prefix);

    // Resolve o caminho final tratando arquivo já existente, substituição segura e colisão.
    DestinationResolution prepare_destination(
        const std::filesystem::path& desired_path,
        OutputMediaType media_type,
        const SourceIdentity& expected,
        const LocaleMeta* required_locale = nullptr,
        const ReplaceConfirmCallback& confirm_replace = nullptr
    );

    void clear_cache();

private:
    struct CacheEntry {
        std::string signature;
        nlohmann::json data;
    };

    std::filesystem::path ffprobe_path_;
    std::unordered_map<std::string, CacheEntry> cache_;
};

} // namespace ytdl::core
