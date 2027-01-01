#pragma once

#include "core/binary_locator.hpp"
#include "core/download_worker.hpp"
#include "core/i18n.hpp"

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ytdl::ui {

enum class NavPage {
    Downloads,
    History,
    Settings,
    Logs
};

enum class QueueStatus {
    Pending,
    Probing,
    Downloading,
    Done,
    Skipped,
    Declined,
    Failed
};

struct QueueItem {
    int id = 0;
    std::string raw_url;
    std::string title;
    std::string stage;
    double progress = 0.0;
    QueueStatus status = QueueStatus::Pending;
    std::string detail;
    std::filesystem::path output_path;
    bool playlist_resolved = false;
};

struct LogEntry {
    core::LogLevel level = core::LogLevel::Info;
    std::string message;
};

enum class ModalKind {
    None,
    VideoInPlaylist,
    MissingAudio,
    ConfirmReplace
};

struct PendingModal {
    ModalKind kind = ModalKind::None;
    std::string title;
    std::string url;
    std::string detail;
    std::vector<std::string> detected_languages;
    bool has_multiple_urls = false;
    bool apply_to_all = false;
    bool from_enqueue = false;
    bool answered = false;

    // Respostas possíveis
    bool bool_answer = false;
    core::MissingAudioDecision audio_decision = core::MissingAudioDecision::DownloadOriginal;
};

class AppState {
public:
    AppState();
    ~AppState();

    void init();
    void load_config();
    void save_config() const;

    // Ações disparadas pela UI
    void add_urls_from_input();
    void import_txt_file(const std::string& file_path);
    void start_queue();
    void cancel_queue();
    void clear_completed();
    void remove_queue_item(int item_id);
    void refresh_binaries();
    void update_ytdlp_async();
    void open_folder(const std::filesystem::path& path) const;
    void set_language_preference(const std::string& pref);

    // Resposta aos modais (chamadas pela thread da UI)
    void resolve_playlist_modal(bool full_playlist, bool apply_to_all);
    void resolve_missing_audio_modal(core::MissingAudioDecision decision);
    void resolve_replace_modal(bool allow_replace);

    // Acesso seguro para renderização
    std::string t(std::string_view key) const;
    std::string active_audio_label() const;
    std::string mode_label(core::DownloadMode mode) const;

    // Estado da UI (acessado sob mutex quando compartilhado com worker)
    mutable std::mutex mutex;
    core::I18n i18n;
    core::DependencyReport deps;

    NavPage active_page = NavPage::Downloads;
    bool console_expanded = true;

    // Entradas e configurações
    std::string url_input;
    int url_input_generation = 0;
    std::string output_dir_input;
    core::DownloadMode mode = core::DownloadMode::BestVP9;
    core::AudioPreference audio_pref = core::AudioPreference::PreferredLanguage;
    bool sync_audio_with_language = true;
    core::PlaylistPolicy playlist_policy = core::PlaylistPolicy::Ask;
    core::MissingAudioPolicy missing_audio_policy = core::MissingAudioPolicy::Ask;
    bool create_collection_subfolder = true;

    // Fila, histórico e logs
    int next_item_id = 1;
    std::vector<QueueItem> queue;
    std::vector<core::ItemResult> history_ok;
    std::vector<core::ItemResult> history_skipped;
    std::vector<core::ItemResult> history_declined;
    std::vector<core::ItemResult> history_failed;
    std::vector<LogEntry> logs;

    // Worker & modais
    std::atomic<bool> worker_running{false};
    std::atomic<bool> updating_ytdlp{false};
    std::atomic<bool> cancel_requested{false};
    std::atomic<uint64_t> revision{1};

    PendingModal modal;
    std::condition_variable modal_cv;

private:
    void append_log_locked(core::LogLevel level, const std::string& message);
    void append_log(core::LogLevel level, const std::string& message);
    void enqueue_parsed_urls_locked(const std::vector<std::string>& urls);
    void process_pending_enqueue_locked();
    bool is_playlist_already_queued_locked(const std::string& list_id) const;
    std::filesystem::path config_file_path() const;
    void join_worker();

    std::vector<std::string> pending_enqueue_urls_;
    std::optional<bool> pending_enqueue_playlist_choice_;
    std::thread worker_thread_;
    std::thread update_thread_;
};

} // namespace ytdl::ui
