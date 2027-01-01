#pragma once

#include "core/binary_locator.hpp"
#include "core/i18n.hpp"
#include "core/media_validator.hpp"
#include "core/probe_engine.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ytdl::core {

enum class LogLevel {
    Info,
    Ok,
    Warn,
    Error
};

enum class ItemOutcome {
    Ok,
    SkippedExists,
    DeclinedByUser,
    Cancelled,
    FailedMetadata,
    FailedVideo,
    FailedAudio,
    FailedMerge,
    FailedOutput,
    FailedThumbnail
};

enum class PlaylistPolicy {
    Ask,
    VideoOnly,
    FullPlaylist
};

enum class MissingAudioDecision {
    DownloadOriginal,
    DownloadOriginalForAll,
    SkipItem
};

enum class MissingAudioPolicy {
    Ask,
    AlwaysOriginal,
    AlwaysSkip
};

struct DownloadConfig {
    DownloadMode mode = DownloadMode::BestVP9;
    AudioPreference audio_preference = AudioPreference::PreferredLanguage;
    LocaleMeta locale;
    std::filesystem::path base_output_dir;
    PlaylistPolicy playlist_policy = PlaylistPolicy::Ask;
    MissingAudioPolicy missing_audio_policy = MissingAudioPolicy::Ask;
    bool create_collection_subfolder = true;
};

struct ProgressEvent {
    std::string item_id;
    std::string title;
    std::string stage;   // "probe", "video", "audio", "merge", "validate", "thumbnail"
    double percent = -1.0;
    std::string raw_line;
};

struct DownloadCallbacks {
    std::function<void(LogLevel, const std::string&)> on_log;
    std::function<void(const ProgressEvent&)> on_progress;

    // Chamado quando uma URL watch?v=...&list=... aparece e playlist_policy == Ask.
    // Retorna {usar_playlist, aplicar_a_todos}.
    std::function<std::pair<bool, bool>(const std::string& url, bool has_multiple_urls)> on_ask_video_in_playlist;

    // Chamado quando o idioma preferido de áudio não existe e missing_audio_policy == Ask.
    std::function<MissingAudioDecision(
        const std::string& title,
        int audio_track_count,
        const std::vector<std::string>& detected_languages
    )> on_ask_missing_audio;

    // Chamado quando um arquivo da mesma origem existe mas precisa ser substituído.
    ReplaceConfirmCallback on_confirm_replace;
};

struct ItemResult {
    ItemOutcome outcome = ItemOutcome::FailedOutput;
    std::string title;
    std::string detail;
    std::filesystem::path output_path;
};

struct BatchSummary {
    std::vector<ItemResult> ok;
    std::vector<ItemResult> skipped;
    std::vector<ItemResult> declined;
    std::vector<ItemResult> failed;
    bool cancelled = false;
};

class DownloadWorker {
public:
    explicit DownloadWorker(DependencyReport deps);

    // Executa um lote completo de URLs/arquivos .txt seguindo toda a lógica do motor.
    BatchSummary run_batch(
        const std::vector<std::string>& raw_inputs,
        const DownloadConfig& config,
        const DownloadCallbacks& callbacks = {},
        std::atomic<bool>* cancel_flag = nullptr
    );

    // Baixa um único item já resolvido.
    ItemResult download_item(
        const std::string& url,
        const std::string& index_prefix,
        const std::string& title,
        const std::string& extractor,
        const std::string& item_id,
        const std::filesystem::path& output_dir,
        const DownloadConfig& config,
        const DownloadCallbacks& callbacks,
        bool& allow_original_for_all,
        const nlohmann::json* reusable_metadata = nullptr,
        std::atomic<bool>* cancel_flag = nullptr
    );

private:
    ItemResult download_mp3_item(
        const std::string& url,
        const std::string& index_prefix,
        const std::string& safe_title,
        const SourceIdentity& identity,
        bool is_youtube,
        const std::filesystem::path& output_dir,
        const DownloadConfig& config,
        const DownloadCallbacks& callbacks,
        bool& allow_original_for_all,
        const nlohmann::json* reusable_metadata,
        std::atomic<bool>* cancel_flag
    );

    ItemResult download_youtube_video_item(
        const std::string& url,
        const std::string& index_prefix,
        const std::string& safe_title,
        const SourceIdentity& identity,
        const std::filesystem::path& output_dir,
        const DownloadConfig& config,
        const DownloadCallbacks& callbacks,
        bool& allow_original_for_all,
        const nlohmann::json* reusable_metadata,
        std::atomic<bool>* cancel_flag
    );

    ItemResult download_generic_video_item(
        const std::string& url,
        const std::string& index_prefix,
        const std::string& safe_title,
        const SourceIdentity& identity,
        const std::filesystem::path& output_dir,
        const DownloadConfig& config,
        const DownloadCallbacks& callbacks,
        std::atomic<bool>* cancel_flag
    );

    ItemResult download_thumbnail_item(
        const std::string& url,
        const std::string& index_prefix,
        const std::string& safe_title,
        const SourceIdentity& identity,
        const std::filesystem::path& output_dir,
        const DownloadCallbacks& callbacks,
        std::atomic<bool>* cancel_flag
    );

    DependencyReport deps_;
    ProbeEngine probe_;
    MediaValidator validator_;
};

} // namespace ytdl::core
