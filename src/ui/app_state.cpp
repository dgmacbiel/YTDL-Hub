#include "ui/app_state.hpp"

#include "core/fs_utils.hpp"
#include "core/process_runner.hpp"
#include "core/url_parser.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace ytdl::ui {

AppState::AppState() = default;

AppState::~AppState() {
    cancel_requested = true;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (modal.kind != ModalKind::None && !modal.answered) {
            modal.answered = true;
            modal.bool_answer = false;
            modal.audio_decision = core::MissingAudioDecision::SkipItem;
            modal_cv.notify_all();
        }
    }
    join_worker();
    if (update_thread_.joinable()) {
        update_thread_.join();
    }
}

void AppState::join_worker() {
    if (worker_thread_.joinable()) {
        worker_thread_.join();
    }
}

void AppState::init() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        i18n.init();
        output_dir_input = core::default_downloads_dir().string();
    }
    load_config();
    refresh_binaries();
    append_log(core::LogLevel::Info, "YTDL-Hub inicializado. Locale ativo: " + i18n.active_meta().code);
}

std::filesystem::path AppState::config_file_path() const {
    auto exe_dir = core::current_executable_path().parent_path();
    std::error_code ec;
    // Modo portátil: se existir config.json ao lado do executável, usa ele.
    auto local_cfg = exe_dir / "config.json";
    if (std::filesystem::exists(local_cfg, ec)) {
        return local_cfg;
    }
#ifdef _WIN32
    if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) {
        return std::filesystem::path(local) / "YTDL-Hub" / "config.json";
    }
    return local_cfg;
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / "ytdl-hub" / "config.json";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".config" / "ytdl-hub" / "config.json";
    }
    return local_cfg;
#endif
}

void AppState::load_config() {
    auto path = config_file_path();
    std::ifstream fh(path);
    if (!fh) return;

    try {
        nlohmann::json j;
        fh >> j;
        std::lock_guard<std::mutex> lock(mutex);
        if (j.contains("language") && j["language"].is_string()) {
            i18n.set_language(j["language"].get<std::string>());
        }
        if (j.contains("output_dir") && j["output_dir"].is_string()) {
            std::string dir = j["output_dir"].get<std::string>();
            if (!dir.empty()) output_dir_input = dir;
        }
        if (j.contains("mode") && j["mode"].is_number_integer()) {
            int m = j["mode"].get<int>();
            if (m >= 1 && m <= 4) mode = static_cast<core::DownloadMode>(m);
        }
        if (j.contains("audio_pref") && j["audio_pref"].is_string()) {
            audio_pref = (j["audio_pref"].get<std::string>() == "original")
                             ? core::AudioPreference::Original
                             : core::AudioPreference::PreferredLanguage;
        }
        if (j.contains("sync_audio_with_language") && j["sync_audio_with_language"].is_boolean()) {
            sync_audio_with_language = j["sync_audio_with_language"].get<bool>();
        }
        if (j.contains("playlist_policy") && j["playlist_policy"].is_number_integer()) {
            int p = j["playlist_policy"].get<int>();
            if (p >= 0 && p <= 2) playlist_policy = static_cast<core::PlaylistPolicy>(p);
        }
        if (j.contains("missing_audio_policy") && j["missing_audio_policy"].is_number_integer()) {
            int p = j["missing_audio_policy"].get<int>();
            if (p >= 0 && p <= 2) missing_audio_policy = static_cast<core::MissingAudioPolicy>(p);
        }
        if (j.contains("create_collection_subfolder") && j["create_collection_subfolder"].is_boolean()) {
            create_collection_subfolder = j["create_collection_subfolder"].get<bool>();
        }
    } catch (...) {
        // Ignora config corrompido
    }
}

void AppState::save_config() const {
    auto path = config_file_path();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    nlohmann::json j;
    {
        std::lock_guard<std::mutex> lock(mutex);
        j["language"] = i18n.preference();
        j["output_dir"] = output_dir_input;
        j["mode"] = static_cast<int>(mode);
        j["audio_pref"] = (audio_pref == core::AudioPreference::Original) ? "original" : "preferred";
        j["sync_audio_with_language"] = sync_audio_with_language;
        j["playlist_policy"] = static_cast<int>(playlist_policy);
        j["missing_audio_policy"] = static_cast<int>(missing_audio_policy);
        j["create_collection_subfolder"] = create_collection_subfolder;
    }

    std::ofstream fh(path);
    if (fh) {
        fh << j.dump(2) << "\n";
    }
}

void AppState::append_log_locked(core::LogLevel level, const std::string& message) {
    logs.push_back(LogEntry{level, message});
    if (logs.size() > 600) {
        logs.erase(logs.begin(), logs.begin() + 100);
    }
    ++revision;
}

void AppState::append_log(core::LogLevel level, const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex);
    append_log_locked(level, message);
}

void AppState::refresh_binaries() {
    auto inspected = core::BinaryLocator::inspect_all();
    std::lock_guard<std::mutex> lock(mutex);
    deps = std::move(inspected);
    ++revision;
}

void AppState::set_language_preference(const std::string& pref) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        i18n.set_language(pref);
        if (sync_audio_with_language) {
            audio_pref = core::AudioPreference::PreferredLanguage;
        }
        append_log_locked(
            core::LogLevel::Info,
            "Idioma alterado: " + i18n.active_meta().name + " (" + i18n.active_meta().code + ")"
        );
    }
    save_config();
}

bool AppState::is_playlist_already_queued_locked(const std::string& list_id) const {
    if (list_id.empty()) return false;
    for (const auto& item : queue) {
        auto existing_id = core::extract_playlist_id_from_url(item.raw_url);
        if (existing_id && *existing_id == list_id) {
            return true;
        }
    }
    return false;
}

void AppState::enqueue_parsed_urls_locked(const std::vector<std::string>& urls) {
    if (urls.empty()) return;
    pending_enqueue_urls_.insert(pending_enqueue_urls_.end(), urls.begin(), urls.end());
    process_pending_enqueue_locked();
}

void AppState::process_pending_enqueue_locked() {
    auto add_item = [&](const std::string& url, bool resolved) {
        QueueItem item;
        item.id = next_item_id++;
        item.raw_url = url;
        item.title = url;
        item.status = QueueStatus::Pending;
        item.playlist_resolved = resolved;
        queue.push_back(std::move(item));
    };

    int added_now = 0;
    while (!pending_enqueue_urls_.empty()) {
        std::string u = pending_enqueue_urls_.front();
        if (core::is_video_in_playlist_url(u)) {
            std::optional<bool> full_playlist_choice;
            if (playlist_policy == core::PlaylistPolicy::VideoOnly) {
                full_playlist_choice = false;
            } else if (playlist_policy == core::PlaylistPolicy::FullPlaylist) {
                full_playlist_choice = true;
            } else if (pending_enqueue_playlist_choice_.has_value()) {
                full_playlist_choice = *pending_enqueue_playlist_choice_;
            }

            if (!full_playlist_choice.has_value()) {
                if (modal.kind == ModalKind::None) {
                    modal = PendingModal{};
                    modal.kind = ModalKind::VideoInPlaylist;
                    modal.url = u;
                    modal.has_multiple_urls = (pending_enqueue_urls_.size() > 1);
                    modal.from_enqueue = true;
                    ++revision;
                }
                break;
            }

            pending_enqueue_urls_.erase(pending_enqueue_urls_.begin());
            if (!*full_playlist_choice) {
                std::string clean_url = core::strip_playlist_params_from_url(u);
                add_item(clean_url, true);
                ++added_now;
                append_log_locked(core::LogLevel::Info, "Usando apenas o vídeo: " + clean_url);
            } else {
                auto list_id = core::extract_playlist_id_from_url(u);
                if (list_id && is_playlist_already_queued_locked(*list_id)) {
                    append_log_locked(core::LogLevel::Warn,
                                      "Playlist repetida já está na fila (" + *list_id + "); pulando.");
                } else {
                    add_item(u, true);
                    ++added_now;
                    append_log_locked(core::LogLevel::Info, "Adicionada playlist inteira à fila: " + u);
                }
            }
        } else {
            pending_enqueue_urls_.erase(pending_enqueue_urls_.begin());
            add_item(u, true);
            ++added_now;
        }
    }

    if (added_now > 0) {
        append_log_locked(core::LogLevel::Ok,
                          std::to_string(added_now) + " URL(s) adicionada(s) à fila.");
    }
    if (pending_enqueue_urls_.empty()) {
        pending_enqueue_playlist_choice_.reset();
    }
    ++revision;
}

void AppState::add_urls_from_input() {
    std::string raw;
    {
        std::lock_guard<std::mutex> lock(mutex);
        raw = url_input;
        url_input.clear();
        ++url_input_generation;
        ++revision;
    }
    if (raw.empty()) return;

    auto parsed = core::parse_input_urls({raw});
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& w : parsed.warnings) {
        append_log_locked(core::LogLevel::Warn, w);
    }
    enqueue_parsed_urls_locked(parsed.urls);
}

void AppState::import_txt_file(const std::string& file_path) {
    if (file_path.empty()) return;
    auto parsed = core::parse_input_urls({file_path});
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& w : parsed.warnings) {
        append_log_locked(core::LogLevel::Warn, w);
    }
    if (!parsed.urls.empty()) {
        append_log_locked(core::LogLevel::Info,
                          "Lidas " + std::to_string(parsed.urls.size()) + " URL(s) de " + file_path);
    }
    enqueue_parsed_urls_locked(parsed.urls);
}

void AppState::remove_queue_item(int item_id) {
    std::lock_guard<std::mutex> lock(mutex);
    queue.erase(std::remove_if(queue.begin(), queue.end(), [&](const QueueItem& q) {
        return q.id == item_id && q.status != QueueStatus::Downloading && q.status != QueueStatus::Probing;
    }), queue.end());
    ++revision;
}

void AppState::clear_completed() {
    std::lock_guard<std::mutex> lock(mutex);
    queue.erase(std::remove_if(queue.begin(), queue.end(), [](const QueueItem& q) {
        return q.status == QueueStatus::Done || q.status == QueueStatus::Skipped ||
               q.status == QueueStatus::Declined;
    }), queue.end());
    ++revision;
}

void AppState::cancel_queue() {
    if (!worker_running.load()) return;
    cancel_requested = true;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (modal.kind != ModalKind::None && !modal.answered) {
            modal.answered = true;
            modal.bool_answer = false;
            modal.audio_decision = core::MissingAudioDecision::SkipItem;
            modal_cv.notify_all();
        }
        append_log_locked(core::LogLevel::Warn, "Cancelamento solicitado; limpando arquivos temporários...");
    }
}

void AppState::start_queue() {
    if (worker_running.load()) return;
    join_worker();

    struct PendingJob {
        int id = 0;
        std::string url;
        bool playlist_resolved = false;
    };
    std::vector<PendingJob> pending_jobs;
    core::DependencyReport local_deps;
    core::DownloadConfig cfg;

    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!deps.core_ready()) {
            append_log_locked(core::LogLevel::Error,
                              "Binários obrigatórios ausentes (yt-dlp, ffmpeg ou ffprobe).");
            return;
        }
        for (auto& item : queue) {
            if (item.status == QueueStatus::Pending || item.status == QueueStatus::Failed) {
                item.status = QueueStatus::Pending;
                item.progress = 0.0;
                item.detail.clear();
                pending_jobs.push_back(PendingJob{item.id, item.raw_url, item.playlist_resolved});
            }
        }
        if (pending_jobs.empty()) {
            append_log_locked(core::LogLevel::Warn, "Nenhum item pendente na fila.");
            return;
        }
        local_deps = deps;
        cfg.mode = mode;
        cfg.audio_preference = audio_pref;
        cfg.locale = i18n.active_meta();
        cfg.base_output_dir = output_dir_input.empty()
                                  ? core::default_downloads_dir()
                                  : std::filesystem::path(output_dir_input);
        cfg.playlist_policy = playlist_policy;
        cfg.missing_audio_policy = missing_audio_policy;
        cfg.create_collection_subfolder = create_collection_subfolder;
    }

    cancel_requested = false;
    worker_running = true;
    ++revision;

    worker_thread_ = std::thread([this, pending_jobs, local_deps, cfg]() {
        core::DownloadWorker worker(local_deps);

        for (std::size_t idx = 0; idx < pending_jobs.size(); ++idx) {
            if (cancel_requested.load()) break;

            const int qid = pending_jobs[idx].id;
            const std::string& raw_url = pending_jobs[idx].url;
            core::DownloadConfig item_cfg = cfg;
            if (pending_jobs[idx].playlist_resolved && core::is_video_in_playlist_url(raw_url)) {
                item_cfg.playlist_policy = core::PlaylistPolicy::FullPlaylist;
            }

            {
                std::lock_guard<std::mutex> lock(mutex);
                for (auto& q : queue) {
                    if (q.id == qid) {
                        q.status = QueueStatus::Probing;
                        q.stage = "probe";
                        break;
                    }
                }
                ++revision;
            }

            core::DownloadCallbacks cb;
            cb.on_log = [this](core::LogLevel lvl, const std::string& msg) {
                append_log(lvl, msg);
            };
            cb.on_progress = [this, qid](const core::ProgressEvent& ev) {
                std::lock_guard<std::mutex> lock(mutex);
                for (auto& q : queue) {
                    if (q.id == qid) {
                        q.status = QueueStatus::Downloading;
                        if (!ev.title.empty()) q.title = ev.title;
                        q.stage = ev.stage;
                        if (ev.percent >= 0.0) q.progress = ev.percent;
                        break;
                    }
                }
                ++revision;
            };
            cb.on_ask_video_in_playlist = [this](const std::string& url, bool multi) -> std::pair<bool, bool> {
                std::unique_lock<std::mutex> lock(mutex);
                modal = PendingModal{};
                modal.kind = ModalKind::VideoInPlaylist;
                modal.url = url;
                modal.has_multiple_urls = multi;
                ++revision;
                modal_cv.wait(lock, [this] { return modal.answered || cancel_requested.load(); });
                bool full_pl = modal.bool_answer;
                bool apply_all = modal.apply_to_all;
                modal.kind = ModalKind::None;
                ++revision;
                return {full_pl, apply_all};
            };
            cb.on_ask_missing_audio = [this](const std::string& title, int /*tracks*/,
                                             const std::vector<std::string>& langs) -> core::MissingAudioDecision {
                std::unique_lock<std::mutex> lock(mutex);
                modal = PendingModal{};
                modal.kind = ModalKind::MissingAudio;
                modal.title = title;
                modal.detected_languages = langs;
                ++revision;
                modal_cv.wait(lock, [this] { return modal.answered || cancel_requested.load(); });
                auto dec = cancel_requested.load() ? core::MissingAudioDecision::SkipItem : modal.audio_decision;
                modal.kind = ModalKind::None;
                ++revision;
                return dec;
            };
            cb.on_confirm_replace = [this](const std::filesystem::path& existing,
                                           const std::string& reason) -> bool {
                std::unique_lock<std::mutex> lock(mutex);
                modal = PendingModal{};
                modal.kind = ModalKind::ConfirmReplace;
                modal.title = existing.filename().string();
                modal.detail = reason;
                ++revision;
                modal_cv.wait(lock, [this] { return modal.answered || cancel_requested.load(); });
                bool allow = !cancel_requested.load() && modal.bool_answer;
                modal.kind = ModalKind::None;
                ++revision;
                return allow;
            };

            auto summary = worker.run_batch({raw_url}, item_cfg, cb, &cancel_requested);

            std::lock_guard<std::mutex> lock(mutex);
            for (const auto& r : summary.ok) history_ok.push_back(r);
            for (const auto& r : summary.skipped) history_skipped.push_back(r);
            for (const auto& r : summary.declined) history_declined.push_back(r);
            for (const auto& r : summary.failed) history_failed.push_back(r);

            for (auto& q : queue) {
                if (q.id == qid) {
                    if (summary.cancelled) {
                        q.status = QueueStatus::Pending;
                        q.stage = "cancelado";
                    } else if (!summary.failed.empty()) {
                        q.status = QueueStatus::Failed;
                        q.title = summary.failed.front().title;
                        q.detail = summary.failed.front().detail;
                    } else if (!summary.ok.empty()) {
                        q.status = QueueStatus::Done;
                        q.progress = 100.0;
                        q.title = summary.ok.front().title;
                        q.output_path = summary.ok.front().output_path;
                    } else if (!summary.skipped.empty()) {
                        q.status = QueueStatus::Skipped;
                        q.progress = 100.0;
                        q.title = summary.skipped.front().title;
                        q.output_path = summary.skipped.front().output_path;
                    } else if (!summary.declined.empty()) {
                        q.status = QueueStatus::Declined;
                        q.title = summary.declined.front().title;
                    } else {
                        q.status = QueueStatus::Failed;
                        q.detail = "sem resultado";
                    }
                    break;
                }
            }
            ++revision;
        }

        worker_running = false;
        ++revision;
    });
}

void AppState::resolve_playlist_modal(bool full_playlist, bool apply_to_all) {
    std::lock_guard<std::mutex> lock(mutex);
    if (modal.kind != ModalKind::VideoInPlaylist) {
        return;
    }

    if (modal.from_enqueue) {
        modal.kind = ModalKind::None;
        modal.from_enqueue = false;
        if (apply_to_all) {
            pending_enqueue_playlist_choice_ = full_playlist;
        }
        if (!pending_enqueue_urls_.empty()) {
            std::string u = pending_enqueue_urls_.front();
            pending_enqueue_urls_.erase(pending_enqueue_urls_.begin());
            if (!full_playlist) {
                std::string clean_url = core::strip_playlist_params_from_url(u);
                QueueItem item;
                item.id = next_item_id++;
                item.raw_url = clean_url;
                item.title = clean_url;
                item.status = QueueStatus::Pending;
                item.playlist_resolved = true;
                queue.push_back(std::move(item));
                append_log_locked(core::LogLevel::Ok, "Usando apenas o vídeo: " + clean_url);
            } else {
                auto list_id = core::extract_playlist_id_from_url(u);
                if (list_id && is_playlist_already_queued_locked(*list_id)) {
                    append_log_locked(core::LogLevel::Warn,
                                      "Playlist repetida já está na fila (" + *list_id + "); pulando.");
                } else {
                    QueueItem item;
                    item.id = next_item_id++;
                    item.raw_url = u;
                    item.title = u;
                    item.status = QueueStatus::Pending;
                    item.playlist_resolved = true;
                    queue.push_back(std::move(item));
                    append_log_locked(core::LogLevel::Ok, "Playlist inteira adicionada à fila: " + u);
                }
            }
        }
        process_pending_enqueue_locked();
        return;
    }

    modal.bool_answer = full_playlist;
    modal.apply_to_all = apply_to_all;
    modal.answered = true;
    modal_cv.notify_all();
    ++revision;
}

void AppState::resolve_missing_audio_modal(core::MissingAudioDecision decision) {
    std::lock_guard<std::mutex> lock(mutex);
    if (modal.kind == ModalKind::MissingAudio) {
        modal.audio_decision = decision;
        modal.answered = true;
        modal_cv.notify_all();
        ++revision;
    }
}

void AppState::resolve_replace_modal(bool allow_replace) {
    std::lock_guard<std::mutex> lock(mutex);
    if (modal.kind == ModalKind::ConfirmReplace) {
        modal.bool_answer = allow_replace;
        modal.answered = true;
        modal_cv.notify_all();
        ++revision;
    }
}

void AppState::update_ytdlp_async() {
    if (updating_ytdlp.load()) return;
    if (update_thread_.joinable()) update_thread_.join();

    std::filesystem::path ytdlp_path;
    {
        std::lock_guard<std::mutex> lock(mutex);
        ytdlp_path = deps.ytdlp.path;
    }
    if (ytdlp_path.empty()) {
        append_log(core::LogLevel::Error, "yt-dlp não encontrado para atualização.");
        return;
    }

    updating_ytdlp = true;
    append_log(core::LogLevel::Info, "Verificando atualização do yt-dlp...");

    update_thread_ = std::thread([this, ytdlp_path]() {
        auto res = core::run_process(ytdlp_path, {"-U"});
        if (res.exit_code == 0) {
            append_log(core::LogLevel::Ok, "yt-dlp verificado/atualizado.");
        } else {
            append_log(core::LogLevel::Warn,
                       "Atualização direta do yt-dlp retornou código " + std::to_string(res.exit_code) +
                       " (em pacotes do sistema, atualize via gerenciador).");
        }
        refresh_binaries();
        updating_ytdlp = false;
        ++revision;
    });
}

void AppState::open_folder(const std::filesystem::path& path) const {
    if (path.empty()) return;
    std::error_code ec;
    auto target = std::filesystem::is_directory(path, ec) ? path : path.parent_path();
    if (target.empty()) return;

#ifdef _WIN32
    ShellExecuteW(nullptr, L"open", target.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    std::thread([target]() {
        core::run_process("xdg-open", {target.string()});
    }).detach();
#endif
}

std::string AppState::t(std::string_view key) const {
    return i18n.t(key);
}

std::string AppState::active_audio_label() const {
    if (audio_pref == core::AudioPreference::Original) {
        return i18n.t("audio.original");
    }
    return i18n.active_meta().code + " (Auto)";
}

std::string AppState::mode_label(core::DownloadMode m) const {
    switch (m) {
        case core::DownloadMode::BestVP9:           return i18n.t("modes.best_vp9");
        case core::DownloadMode::Max1080H264:       return i18n.t("modes.1080_h264");
        case core::DownloadMode::AudioMp3:          return i18n.t("modes.audio_mp3");
        case core::DownloadMode::YoutubeThumbnails: return i18n.t("modes.yt_thumbs");
    }
    return i18n.t("modes.best_vp9");
}

} // namespace ytdl::ui
