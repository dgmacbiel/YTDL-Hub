#pragma once

#include "core/binary_locator.hpp"
#include "core/i18n.hpp"

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace ytdl::core {

enum class DownloadMode {
    BestVP9 = 1,
    Max1080H264 = 2,
    AudioMp3 = 3,
    YoutubeThumbnails = 4
};

enum class AudioPreference {
    PreferredLanguage,
    Original
};

enum class YtdlpProfile {
    Probe,
    Media
};

enum class AnalysisProfile {
    Full,
    AudioOnly
};

struct PlaylistEntryInfo {
    std::string url;
    std::string title;
    std::string extractor;
    std::string item_id;
    std::vector<std::string> thumbnail_urls;
};

struct ProbeSummary {
    bool is_playlist = false;
    int playlist_count = 0;
    std::string title;
    std::string extractor;
    std::string item_id;
    bool has_formats = false;
    bool reusable = false;
    nlohmann::json raw_json;
    std::vector<PlaylistEntryInfo> entries;
};

struct FormatCandidate {
    std::string format_id;
    std::string description_or_lang;
};

struct MediaFormatsAnalysis {
    int audio_track_count = 0;
    std::vector<std::string> detected_languages;
    std::vector<FormatCandidate> audio_candidates;
    std::vector<FormatCandidate> video_candidates;
    std::string error;
    bool ok = false;
};

struct YtdlpRunResult {
    int exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
    bool cancelled = false;
};

class ProbeEngine {
public:
    explicit ProbeEngine(DependencyReport deps);

    // Monta os argumentos base do yt-dlp conforme perfil (probe leve ou media completo).
    std::vector<std::string> build_base_args(YtdlpProfile profile, bool with_progress = false) const;

    // Executa o yt-dlp de forma centralizada.
    YtdlpRunResult run_ytdlp(
        YtdlpProfile profile,
        const std::vector<std::string>& extra_args,
        bool with_progress = false,
        const std::function<void(const std::string&)>& on_stdout_line = nullptr,
        const std::function<void(const std::string&)>& on_stderr_line = nullptr,
        std::atomic<bool>* cancel_flag = nullptr
    ) const;

    // Faz o probe inicial (--flat-playlist -J) de uma URL (vídeo único ou playlist/canal).
    std::optional<ProbeSummary> probe_input(
        std::string_view url,
        std::string* error_out = nullptr,
        std::atomic<bool>* cancel_flag = nullptr
    ) const;

    // Analisa formatos de áudio (priorizando locale.audio_priority) e vídeo (VP9 ou H.264 <= 1080p).
    // Se reusable_metadata for fornecido, evita uma segunda chamada ao yt-dlp -J.
    MediaFormatsAnalysis analyze_media_formats(
        std::string_view video_url,
        DownloadMode mode,
        AudioPreference audio_pref,
        const LocaleMeta& locale,
        AnalysisProfile analysis_profile = AnalysisProfile::Full,
        const nlohmann::json* reusable_metadata = nullptr,
        std::atomic<bool>* cancel_flag = nullptr
    ) const;

    // Fallback usando `yt-dlp -F` quando o JSON não rotulou o idioma desejado.
    std::vector<FormatCandidate> recover_audio_formats_from_table(
        std::string_view video_url,
        const nlohmann::json& metadata,
        const LocaleMeta& locale,
        std::atomic<bool>* cancel_flag = nullptr
    ) const;

    const DependencyReport& deps() const noexcept { return deps_; }

private:
    DependencyReport deps_;
};

} // namespace ytdl::core
