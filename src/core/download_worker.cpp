#include "core/download_worker.hpp"
#include "core/fs_utils.hpp"
#include "core/process_runner.hpp"
#include "core/url_parser.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <regex>
#include <sstream>
#include <unordered_set>

namespace ytdl::core {

namespace {

void emit_log(const DownloadCallbacks& cb, LogLevel level, const std::string& msg) {
    if (cb.on_log) {
        cb.on_log(level, msg);
    }
}

void emit_progress(
    const DownloadCallbacks& cb,
    const std::string& item_id,
    const std::string& title,
    const std::string& stage,
    double percent,
    const std::string& raw_line = ""
) {
    if (cb.on_progress) {
        cb.on_progress(ProgressEvent{item_id, title, stage, percent, raw_line});
    }
}

double parse_ytdlp_percent(const std::string& line) {
    static const std::regex kPctRe(R"(\[download\]\s+([0-9]+(?:\.[0-9]+)?)%)");
    std::smatch m;
    if (std::regex_search(line, m, kPctRe)) {
        try {
            return std::stod(m[1].str());
        } catch (...) {
            return -1.0;
        }
    }
    return -1.0;
}

std::string join_strings(const std::vector<std::string>& items, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out.append(sep);
        out += items[i];
    }
    return out;
}

void append_source_metadata_args(std::vector<std::string>& args, const SourceIdentity& id) {
    args.push_back("-metadata");
    args.push_back("source_id=" + id.item_id);
    args.push_back("-metadata");
    args.push_back("source_url=" + id.url);
    args.push_back("-metadata");
    args.push_back("source_extractor=" + id.extractor);
}

void append_audio_metadata_args(
    std::vector<std::string>& args,
    OutputMediaType media_type,
    const std::string& selected_lang,
    const LocaleMeta& locale
) {
    if (selected_lang.empty()) return;

    std::string iso = !locale.audio_iso639_2.empty() ? locale.audio_iso639_2 : "und";
    std::string track_title = !locale.audio_track_title.empty() ? locale.audio_track_title : selected_lang;

    if (media_type == OutputMediaType::Audio) {
        args.push_back("-metadata");
        args.push_back("language=" + iso);
        args.push_back("-metadata");
        args.push_back("audio_language=" + selected_lang);
    } else {
        args.push_back("-metadata:s:a:0");
        args.push_back("language=" + iso);
        args.push_back("-metadata:s:a:0");
        args.push_back("title=" + track_title);
        args.push_back("-disposition:a:0");
        args.push_back("default");
    }
}

bool atomic_publish_file(
    const std::filesystem::path& src,
    const std::filesystem::path& dst,
    std::string* error_out = nullptr
) {
    std::error_code ec;
    std::filesystem::rename(src, dst, ec);
    if (!ec) return true;

    // Em Windows, rename pode falhar se o destino já existir.
    std::filesystem::remove(dst, ec);
    ec.clear();
    std::filesystem::rename(src, dst, ec);
    if (!ec) return true;

    if (error_out) *error_out = ec.message();
    return false;
}

void record_outcome(BatchSummary& summary, const ItemResult& item) {
    switch (item.outcome) {
        case ItemOutcome::Ok:
            summary.ok.push_back(item);
            break;
        case ItemOutcome::SkippedExists:
            summary.skipped.push_back(item);
            break;
        case ItemOutcome::DeclinedByUser:
            summary.declined.push_back(item);
            break;
        case ItemOutcome::Cancelled:
            summary.cancelled = true;
            break;
        default:
            summary.failed.push_back(item);
            break;
    }
}

std::string generic_format_selector(DownloadMode mode) {
    if (mode == DownloadMode::Max1080H264) {
        return "bestvideo[height<=1080]+bestaudio/best[height<=1080]";
    }
    return "bestvideo+bestaudio/best";
}

std::string video_fallback_selector(DownloadMode mode) {
    if (mode == DownloadMode::Max1080H264) {
        return "bestvideo[height<=1080]/best[height<=1080]";
    }
    return "bestvideo/best";
}

} // namespace

DownloadWorker::DownloadWorker(DependencyReport deps)
    : deps_(std::move(deps)),
      probe_(deps_),
      validator_(deps_.ffprobe.path) {}

BatchSummary DownloadWorker::run_batch(
    const std::vector<std::string>& raw_inputs,
    const DownloadConfig& config,
    const DownloadCallbacks& callbacks,
    std::atomic<bool>* cancel_flag
) {
    BatchSummary summary;
    auto parsed = parse_input_urls(raw_inputs);
    for (const auto& w : parsed.warnings) {
        emit_log(callbacks, LogLevel::Warn, w);
    }
    if (parsed.urls.empty()) {
        emit_log(callbacks, LogLevel::Error, "Nenhuma URL válida encontrada na entrada.");
        return summary;
    }

    std::error_code ec;
    std::filesystem::create_directories(config.base_output_dir, ec);
    if (ec) {
        emit_log(callbacks, LogLevel::Error, "Falha ao criar pasta base: " + config.base_output_dir.string());
        return summary;
    }

    PlaylistPolicy batch_playlist_policy = config.playlist_policy;
    bool allow_original_for_all = (config.missing_audio_policy == MissingAudioPolicy::AlwaysOriginal);
    std::unordered_set<std::string> seen_playlist_ids;

    struct ProbedBatchEntry {
        std::string url;
        ProbeSummary summary;
    };
    std::vector<ProbedBatchEntry> entries;

    for (std::size_t i = 0; i < parsed.urls.size(); ++i) {
        if (cancel_flag && cancel_flag->load()) {
            summary.cancelled = true;
            return summary;
        }

        std::string url = parsed.urls[i];
        if (is_video_in_playlist_url(url)) {
            bool use_playlist = false;
            if (batch_playlist_policy == PlaylistPolicy::VideoOnly) {
                use_playlist = false;
            } else if (batch_playlist_policy == PlaylistPolicy::FullPlaylist) {
                use_playlist = true;
            } else if (callbacks.on_ask_video_in_playlist) {
                auto [pl, apply_all] = callbacks.on_ask_video_in_playlist(url, parsed.urls.size() > 1);
                use_playlist = pl;
                if (apply_all) {
                    batch_playlist_policy = pl ? PlaylistPolicy::FullPlaylist : PlaylistPolicy::VideoOnly;
                }
            }

            if (!use_playlist) {
                url = strip_playlist_params_from_url(url);
                emit_log(callbacks, LogLevel::Info, "Usando apenas o vídeo: " + url);
            } else {
                auto list_id = extract_playlist_id_from_url(url);
                if (list_id && !seen_playlist_ids.insert(*list_id).second) {
                    emit_log(callbacks, LogLevel::Warn, "Playlist repetida já incluída no lote (" + *list_id + "); pulando.");
                    continue;
                }
                emit_log(callbacks, LogLevel::Info, "Mantendo a playlist inteira: " + url);
            }
        }

        emit_log(callbacks, LogLevel::Info,
                 "Analisando URL [" + std::to_string(i + 1) + "/" + std::to_string(parsed.urls.size()) + "]: " + url);
        std::string probe_err;
        auto probed = probe_.probe_input(url, &probe_err, cancel_flag);
        if (!probed) {
            if (cancel_flag && cancel_flag->load()) {
                summary.cancelled = true;
                return summary;
            }
            emit_log(callbacks, LogLevel::Error, "Falha ao analisar URL: " + probe_err);
            record_outcome(summary, ItemResult{ItemOutcome::FailedMetadata, url, "análise inicial", {}});
            continue;
        }

        if (probed->is_playlist) {
            emit_log(callbacks, LogLevel::Info,
                     "Playlist/página detectada (" + probed->title + "): " + std::to_string(probed->playlist_count) + " vídeo(s).");
        } else {
            emit_log(callbacks, LogLevel::Info, "Vídeo único detectado: " + probed->title);
        }

        entries.push_back(ProbedBatchEntry{url, std::move(*probed)});
    }

    for (const auto& entry : entries) {
        if (cancel_flag && cancel_flag->load()) {
            summary.cancelled = true;
            return summary;
        }

        if (config.mode == DownloadMode::YoutubeThumbnails) {
            if (!entry.summary.is_playlist || !is_youtube_item(entry.summary.extractor, entry.url)) {
                emit_log(callbacks, LogLevel::Warn,
                         "Modo thumbnails só se aplica a páginas/playlists do YouTube; ignorando: " + entry.summary.title);
                record_outcome(summary, ItemResult{ItemOutcome::DeclinedByUser, entry.summary.title, "", {}});
                continue;
            }
        }

        std::filesystem::path output_dir = config.base_output_dir;
        if (entry.summary.is_playlist && config.create_collection_subfolder) {
            std::string fallback = "colecao_" + (!entry.summary.item_id.empty() ? entry.summary.item_id : "downloads");
            std::string dir_name = sanitize_path_component(entry.summary.title, fallback);
            output_dir /= dir_name;
            std::filesystem::create_directories(output_dir, ec);
            if (ec) {
                emit_log(callbacks, LogLevel::Error, "Não foi possível criar pasta da coleção: " + output_dir.string());
                record_outcome(summary, ItemResult{ItemOutcome::FailedOutput, entry.summary.title, "pasta de saída", {}});
                continue;
            }
        }

        if (entry.summary.is_playlist) {
            const int total = static_cast<int>(entry.summary.entries.size());
            int width = static_cast<int>(std::to_string(total).size());
            if (width < 2) width = 2;

            for (int idx = 0; idx < total; ++idx) {
                if (cancel_flag && cancel_flag->load()) {
                    summary.cancelled = true;
                    return summary;
                }
                const auto& item = entry.summary.entries[static_cast<std::size_t>(idx)];
                std::ostringstream prefix;
                prefix << std::setw(width) << std::setfill('0') << (idx + 1) << " - ";

                if (item.url.empty()) {
                    emit_log(callbacks, LogLevel::Error, "Entrada sem URL utilizável: " + item.title);
                    record_outcome(summary, ItemResult{ItemOutcome::FailedMetadata, item.title, "metadados", {}});
                    continue;
                }

                auto res = download_item(
                    item.url, prefix.str(), item.title, item.extractor, item.item_id,
                    output_dir, config, callbacks, allow_original_for_all, nullptr, cancel_flag
                );
                record_outcome(summary, res);
            }
        } else {
            const nlohmann::json* reusable = entry.summary.reusable ? &entry.summary.raw_json : nullptr;
            auto res = download_item(
                entry.url, "", entry.summary.title, entry.summary.extractor, entry.summary.item_id,
                output_dir, config, callbacks, allow_original_for_all, reusable, cancel_flag
            );
            record_outcome(summary, res);
        }
    }

    return summary;
}

ItemResult DownloadWorker::download_item(
    const std::string& url,
    const std::string& index_prefix,
    const std::string& title,
    const std::string& extractor,
    const std::string& item_id,
    const std::filesystem::path& output_dir,
    const DownloadConfig& config,
    const DownloadCallbacks& callbacks,
    bool& allow_original_for_all,
    const nlohmann::json* reusable_metadata,
    std::atomic<bool>* cancel_flag
) {
    const std::string safe_title = sanitize_path_component(title, "video_" + (item_id.empty() ? "sem_id" : item_id));
    const SourceIdentity identity{item_id.empty() ? "video" : item_id, url, extractor};
    const bool is_yt = is_youtube_item(extractor, url);

    switch (config.mode) {
        case DownloadMode::AudioMp3:
            return download_mp3_item(
                url, index_prefix, safe_title, identity, is_yt, output_dir,
                config, callbacks, allow_original_for_all, reusable_metadata, cancel_flag
            );
        case DownloadMode::YoutubeThumbnails:
            return download_thumbnail_item(
                url, index_prefix, safe_title, identity, output_dir, callbacks, cancel_flag
            );
        case DownloadMode::BestVP9:
        case DownloadMode::Max1080H264:
            if (is_yt) {
                return download_youtube_video_item(
                    url, index_prefix, safe_title, identity, output_dir,
                    config, callbacks, allow_original_for_all, reusable_metadata, cancel_flag
                );
            }
            return download_generic_video_item(
                url, index_prefix, safe_title, identity, output_dir,
                config, callbacks, cancel_flag
            );
    }
    return ItemResult{ItemOutcome::FailedOutput, safe_title, "modo inválido", {}};
}

ItemResult DownloadWorker::download_thumbnail_item(
    const std::string& url,
    const std::string& index_prefix,
    const std::string& safe_title,
    const SourceIdentity& identity,
    const std::filesystem::path& output_dir,
    const DownloadCallbacks& callbacks,
    std::atomic<bool>* cancel_flag
) {
    auto base_dest = output_dir / (index_prefix + safe_title);
    if (auto existing = validator_.find_existing_thumbnail(base_dest)) {
        emit_log(callbacks, LogLevel::Warn, "Thumbnail já existe e foi validada, pulando: " + existing->string());
        return ItemResult{ItemOutcome::SkippedExists, safe_title, "", *existing};
    }

    std::string tmp_err;
    auto temp_dir = ScopedOutputTempDir::create(output_dir, identity.item_id + "-thumb", &tmp_err);
    if (!temp_dir) {
        emit_log(callbacks, LogLevel::Error, "Falha ao criar diretório temporário: " + tmp_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "temporário de saída", {}};
    }

    emit_progress(callbacks, identity.item_id, safe_title, "thumbnail", 0.0);
    auto thumb_prefix = temp_dir->path() / "thumb";
    auto res = probe_.run_ytdlp(
        YtdlpProfile::Media,
        {"--no-playlist", "--skip-download", "--write-thumbnail",
         "-o", thumb_prefix.string() + ".%(ext)s", url},
        false, nullptr, nullptr, cancel_flag
    );
    if (res.cancelled) {
        return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
    }

    auto generated = validator_.find_generated_thumbnail(thumb_prefix);
    if (!generated) {
        emit_log(callbacks, LogLevel::Error, "Nenhuma thumbnail válida encontrada para: " + safe_title);
        return ItemResult{ItemOutcome::FailedThumbnail, safe_title, "thumbnail", {}};
    }

    std::string ext = generated->extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto final_file = std::filesystem::path(base_dest.string() + ext);

    std::string move_err;
    if (!atomic_publish_file(*generated, final_file, &move_err)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao salvar thumbnail: " + move_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    emit_progress(callbacks, identity.item_id, safe_title, "thumbnail", 100.0);
    emit_log(callbacks, LogLevel::Ok, "Thumbnail salva: " + final_file.string());
    return ItemResult{ItemOutcome::Ok, safe_title, "", final_file};
}

ItemResult DownloadWorker::download_mp3_item(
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
) {
    MediaFormatsAnalysis analysis;
    bool use_preferred = false;

    if (is_youtube && config.audio_preference == AudioPreference::PreferredLanguage) {
        emit_progress(callbacks, identity.item_id, safe_title, "probe", -1.0);
        analysis = probe_.analyze_media_formats(
            url, config.mode, config.audio_preference, config.locale,
            AnalysisProfile::AudioOnly, reusable_metadata, cancel_flag
        );
        if (cancel_flag && cancel_flag->load()) {
            return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
        }
        if (!analysis.ok) {
            emit_log(callbacks, LogLevel::Error, analysis.error);
            return ItemResult{ItemOutcome::FailedMetadata, safe_title, "metadados de mídia", {}};
        }
        if (!analysis.audio_candidates.empty()) {
            use_preferred = true;
            emit_log(callbacks, LogLevel::Info,
                     "Áudio preferencial encontrado: " + analysis.audio_candidates.front().description_or_lang);
        }
    }

    auto desired_path = output_dir / (index_prefix + safe_title + ".mp3");
    const LocaleMeta* req_locale = use_preferred ? &config.locale : nullptr;
    auto dest = validator_.prepare_destination(
        desired_path, OutputMediaType::Audio, identity, req_locale, callbacks.on_confirm_replace
    );
    if (!dest.warning.empty()) emit_log(callbacks, LogLevel::Warn, dest.warning);
    if (dest.action == DestinationResolution::Action::SkipExisting) {
        emit_log(callbacks, LogLevel::Warn, "Já existe e foi validado, pulando: " + safe_title);
        return ItemResult{ItemOutcome::SkippedExists, safe_title, "", dest.final_path};
    }
    if (dest.action == DestinationResolution::Action::Error) {
        emit_log(callbacks, LogLevel::Error, dest.error);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    // Se YouTube multi-faixa não tem o idioma preferido, decide se usa original
    if (is_youtube && config.audio_preference == AudioPreference::PreferredLanguage &&
        !use_preferred && analysis.audio_track_count > 1 && !allow_original_for_all) {
        if (config.missing_audio_policy == MissingAudioPolicy::AlwaysSkip) {
            return ItemResult{ItemOutcome::DeclinedByUser, safe_title, "", {}};
        }
        if (config.missing_audio_policy == MissingAudioPolicy::Ask && callbacks.on_ask_missing_audio) {
            auto decision = callbacks.on_ask_missing_audio(
                safe_title, analysis.audio_track_count, analysis.detected_languages
            );
            if (decision == MissingAudioDecision::SkipItem) {
                emit_log(callbacks, LogLevel::Warn, "Ignorado pelo usuário: " + safe_title);
                return ItemResult{ItemOutcome::DeclinedByUser, safe_title, "", {}};
            }
            if (decision == MissingAudioDecision::DownloadOriginalForAll) {
                allow_original_for_all = true;
            }
        }
    }

    std::string tmp_err;
    auto temp_dir = ScopedOutputTempDir::create(output_dir, identity.item_id + "-audio", &tmp_err);
    if (!temp_dir) {
        emit_log(callbacks, LogLevel::Error, tmp_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "temporário de saída", {}};
    }

    auto temp_base = temp_dir->path() / "audio";
    auto temp_mp3 = temp_dir->path() / "audio.mp3";
    std::string selected_lang;
    bool audio_ok = false;

    auto try_mp3_selector = [&](const std::string& selector) -> bool {
        std::error_code ec;
        std::filesystem::remove(temp_mp3, ec);
        auto on_line = [&](const std::string& line) {
            double pct = parse_ytdlp_percent(line);
            if (pct >= 0.0) emit_progress(callbacks, identity.item_id, safe_title, "audio", pct, line);
        };
        auto r = probe_.run_ytdlp(
            YtdlpProfile::Media,
            {"--no-playlist", "-f", selector, "-x", "--audio-format", "mp3", "--audio-quality", "0",
             "--embed-thumbnail", "--convert-thumbnails", "jpg",
             "-o", temp_base.string() + ".%(ext)s", url},
            true, on_line, nullptr, cancel_flag
        );
        if (r.cancelled) return false;
        return r.exit_code == 0 && std::filesystem::exists(temp_mp3) &&
               validator_.validate_media(temp_mp3, ValidationRequirement::HasAudio);
    };

    if (use_preferred) {
        for (const auto& cand : analysis.audio_candidates) {
            if (cancel_flag && cancel_flag->load()) {
                return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
            }
            emit_log(callbacks, LogLevel::Info,
                     "Tentando áudio " + cand.description_or_lang + " (formato " + cand.format_id + "): " + safe_title);
            if (try_mp3_selector(cand.format_id)) {
                selected_lang = cand.description_or_lang;
                audio_ok = true;
                break;
            }
        }
    } else {
        audio_ok = try_mp3_selector("bestaudio/best");
    }

    if (cancel_flag && cancel_flag->load()) {
        return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
    }
    if (!audio_ok) {
        emit_log(callbacks, LogLevel::Error, "Falha ao baixar áudio MP3: " + safe_title);
        return ItemResult{ItemOutcome::FailedAudio, safe_title, "áudio", {}};
    }

    // Grava metadados de origem/idioma com ffmpeg e publica atomicamente
    emit_progress(callbacks, identity.item_id, safe_title, "validate", -1.0);
    auto tagged = temp_dir->path() / "tagged.mp3";
    std::vector<std::string> ff_args = {"-y", "-loglevel", "error", "-i", temp_mp3.string(), "-map", "0", "-c", "copy"};
    append_source_metadata_args(ff_args, identity);
    append_audio_metadata_args(ff_args, OutputMediaType::Audio, selected_lang, config.locale);
    ff_args.push_back(tagged.string());

    auto ff_res = run_process(deps_.ffmpeg.path, ff_args);
    if (ff_res.exit_code != 0 || !validator_.validate_media(tagged, ValidationRequirement::HasAudio)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao gravar/validar metadados MP3: " + safe_title);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "metadados de saída", {}};
    }

    std::string move_err;
    if (!atomic_publish_file(tagged, dest.final_path, &move_err)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao mover arquivo final: " + move_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    emit_log(callbacks, LogLevel::Ok, "Concluído: " + dest.final_path.string());
    return ItemResult{ItemOutcome::Ok, safe_title, "", dest.final_path};
}

ItemResult DownloadWorker::download_generic_video_item(
    const std::string& url,
    const std::string& index_prefix,
    const std::string& safe_title,
    const SourceIdentity& identity,
    const std::filesystem::path& output_dir,
    const DownloadConfig& config,
    const DownloadCallbacks& callbacks,
    std::atomic<bool>* cancel_flag
) {
    auto desired_path = output_dir / (index_prefix + safe_title + ".mkv");
    auto dest = validator_.prepare_destination(
        desired_path, OutputMediaType::Video, identity, nullptr, callbacks.on_confirm_replace
    );
    if (!dest.warning.empty()) emit_log(callbacks, LogLevel::Warn, dest.warning);
    if (dest.action == DestinationResolution::Action::SkipExisting) {
        emit_log(callbacks, LogLevel::Warn, "Já existe e foi validado, pulando: " + safe_title);
        return ItemResult{ItemOutcome::SkippedExists, safe_title, "", dest.final_path};
    }
    if (dest.action == DestinationResolution::Action::Error) {
        emit_log(callbacks, LogLevel::Error, dest.error);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    std::string tmp_err;
    auto temp_dir = ScopedOutputTempDir::create(output_dir, identity.item_id + "-generic", &tmp_err);
    if (!temp_dir) {
        emit_log(callbacks, LogLevel::Error, tmp_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "temporário de saída", {}};
    }

    auto temp_base = temp_dir->path() / "generic";
    auto temp_mkv = temp_dir->path() / "generic.mkv";
    auto on_line = [&](const std::string& line) {
        double pct = parse_ytdlp_percent(line);
        if (pct >= 0.0) emit_progress(callbacks, identity.item_id, safe_title, "video", pct, line);
    };

    auto res = probe_.run_ytdlp(
        YtdlpProfile::Media,
        {"--no-playlist", "-f", generic_format_selector(config.mode),
         "--merge-output-format", "mkv", "--remux-video", "mkv",
         "-o", temp_base.string() + ".%(ext)s", url},
        true, on_line, nullptr, cancel_flag
    );
    if (res.cancelled) {
        return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
    }
    if (res.exit_code != 0 || !std::filesystem::exists(temp_mkv) ||
        !validator_.validate_media(temp_mkv, ValidationRequirement::HasVideoAndAudio)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao baixar vídeo genérico: " + safe_title);
        return ItemResult{ItemOutcome::FailedVideo, safe_title, "vídeo", {}};
    }

    auto tagged = temp_dir->path() / "tagged.mkv";
    std::vector<std::string> ff_args = {"-y", "-loglevel", "error", "-i", temp_mkv.string(), "-map", "0", "-c", "copy"};
    append_source_metadata_args(ff_args, identity);
    ff_args.push_back(tagged.string());

    auto ff_res = run_process(deps_.ffmpeg.path, ff_args);
    if (ff_res.exit_code != 0 || !validator_.validate_media(tagged, ValidationRequirement::HasVideoAndAudio)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao gravar metadados de saída: " + safe_title);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "metadados de saída", {}};
    }

    std::string move_err;
    if (!atomic_publish_file(tagged, dest.final_path, &move_err)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao mover arquivo final: " + move_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    emit_log(callbacks, LogLevel::Ok, "Concluído: " + dest.final_path.string());
    return ItemResult{ItemOutcome::Ok, safe_title, "", dest.final_path};
}

ItemResult DownloadWorker::download_youtube_video_item(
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
) {
    emit_progress(callbacks, identity.item_id, safe_title, "probe", -1.0);
    auto analysis = probe_.analyze_media_formats(
        url, config.mode, config.audio_preference, config.locale,
        AnalysisProfile::Full, reusable_metadata, cancel_flag
    );
    if (cancel_flag && cancel_flag->load()) {
        return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
    }
    if (!analysis.ok) {
        emit_log(callbacks, LogLevel::Error, analysis.error);
        return ItemResult{ItemOutcome::FailedMetadata, safe_title, "metadados de mídia", {}};
    }

    bool use_preferred_audio = false;
    if (config.audio_preference == AudioPreference::Original) {
        emit_log(callbacks, LogLevel::Info, "Usando áudio original/padrão do vídeo.");
    } else if (!analysis.audio_candidates.empty()) {
        use_preferred_audio = true;
        emit_log(callbacks, LogLevel::Info,
                 "Áudio preferencial encontrado: " + analysis.audio_candidates.front().description_or_lang +
                 " (formato " + analysis.audio_candidates.front().format_id + ")");
    }

    auto desired_path = output_dir / (index_prefix + safe_title + ".mkv");
    const LocaleMeta* req_locale = use_preferred_audio ? &config.locale : nullptr;
    auto dest = validator_.prepare_destination(
        desired_path, OutputMediaType::Video, identity, req_locale, callbacks.on_confirm_replace
    );
    if (!dest.warning.empty()) emit_log(callbacks, LogLevel::Warn, dest.warning);
    if (dest.action == DestinationResolution::Action::SkipExisting) {
        emit_log(callbacks, LogLevel::Warn, "Já existe e foi validado, pulando: " + safe_title);
        return ItemResult{ItemOutcome::SkippedExists, safe_title, "", dest.final_path};
    }
    if (dest.action == DestinationResolution::Action::Error) {
        emit_log(callbacks, LogLevel::Error, dest.error);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    // Se só há uma faixa sem idioma rotulado (comum em músicas/vídeos BR),
    // baixa direto sem interromper com modal. Pergunta apenas quando há
    // múltiplas faixas ou um idioma diferente explicitamente detectado.
    const bool has_non_preferred_indicator =
        analysis.audio_track_count > 1 || !analysis.detected_languages.empty();

    if (config.audio_preference == AudioPreference::PreferredLanguage &&
        !use_preferred_audio && !allow_original_for_all) {
        if (!has_non_preferred_indicator) {
            emit_log(callbacks, LogLevel::Info,
                     "Faixa única sem idioma rotulado; baixando áudio padrão.");
        } else if (config.missing_audio_policy == MissingAudioPolicy::AlwaysSkip) {
            return ItemResult{ItemOutcome::DeclinedByUser, safe_title, "", {}};
        } else if (config.missing_audio_policy == MissingAudioPolicy::Ask && callbacks.on_ask_missing_audio) {
            auto decision = callbacks.on_ask_missing_audio(
                safe_title, analysis.audio_track_count, analysis.detected_languages
            );
            if (decision == MissingAudioDecision::SkipItem) {
                emit_log(callbacks, LogLevel::Warn, "Ignorado pelo usuário: " + safe_title);
                return ItemResult{ItemOutcome::DeclinedByUser, safe_title, "", {}};
            }
            if (decision == MissingAudioDecision::DownloadOriginalForAll) {
                allow_original_for_all = true;
            }
        } else {
            emit_log(callbacks, LogLevel::Warn,
                     "Idioma preferido ausente (" + join_strings(analysis.detected_languages, ", ") +
                     "); seguindo com áudio original.");
        }
    }

    std::string tmp_err;
    auto streams_dir = ScopedOutputTempDir::create(output_dir, identity.item_id + "-streams", &tmp_err);
    if (!streams_dir) {
        emit_log(callbacks, LogLevel::Error, tmp_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "temporário de saída", {}};
    }

    // 1) Stream de vídeo
    auto video_prefix = streams_dir->path() / "video";
    std::optional<std::filesystem::path> video_file;
    auto download_stream = [&](const std::filesystem::path& prefix, const std::string& selector,
                               ValidationRequirement req, const std::string& stage) -> std::optional<std::filesystem::path> {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(prefix.parent_path(), ec)) {
            if (entry.path().filename().string().rfind(prefix.filename().string() + ".", 0) == 0) {
                std::filesystem::remove(entry.path(), ec);
            }
        }
        auto on_line = [&](const std::string& line) {
            double pct = parse_ytdlp_percent(line);
            if (pct >= 0.0) emit_progress(callbacks, identity.item_id, safe_title, stage, pct, line);
        };
        auto r = probe_.run_ytdlp(
            YtdlpProfile::Media,
            {"--no-playlist", "-f", selector, "-o", prefix.string() + ".%(ext)s", url},
            true, on_line, nullptr, cancel_flag
        );
        if (r.cancelled || r.exit_code != 0) return std::nullopt;
        return validator_.find_generated_file(prefix, req);
    };

    for (const auto& cand : analysis.video_candidates) {
        if (cancel_flag && cancel_flag->load()) {
            return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
        }
        emit_log(callbacks, LogLevel::Info, "Tentando vídeo " + cand.description_or_lang + ": " + safe_title);
        video_file = download_stream(video_prefix, cand.format_id, ValidationRequirement::HasVideo, "video");
        if (video_file) break;
        emit_log(callbacks, LogLevel::Warn, "Falha no formato de vídeo " + cand.format_id + "; tentando próximo.");
    }
    if (!video_file) {
        if (cancel_flag && cancel_flag->load()) {
            return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
        }
        emit_log(callbacks, LogLevel::Warn, "Candidatos estruturados falharam; tentando seletor genérico.");
        video_file = download_stream(video_prefix, video_fallback_selector(config.mode), ValidationRequirement::HasVideo, "video");
    }
    if (!video_file) {
        if (cancel_flag && cancel_flag->load()) {
            return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
        }
        emit_log(callbacks, LogLevel::Error, "Falha ao baixar stream de vídeo: " + safe_title);
        return ItemResult{ItemOutcome::FailedVideo, safe_title, "vídeo", {}};
    }

    // 2) Stream de áudio
    auto audio_prefix = streams_dir->path() / "audio";
    std::optional<std::filesystem::path> audio_file;
    std::string selected_lang;

    if (use_preferred_audio) {
        for (const auto& cand : analysis.audio_candidates) {
            if (cancel_flag && cancel_flag->load()) {
                return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
            }
            emit_log(callbacks, LogLevel::Info,
                     "Tentando áudio " + cand.description_or_lang + " (formato " + cand.format_id + "): " + safe_title);
            audio_file = download_stream(audio_prefix, cand.format_id, ValidationRequirement::HasAudio, "audio");
            if (audio_file) {
                selected_lang = cand.description_or_lang;
                break;
            }
            emit_log(callbacks, LogLevel::Warn, "Falha no formato de áudio " + cand.format_id + "; tentando próximo.");
        }
    } else {
        audio_file = download_stream(audio_prefix, "bestaudio", ValidationRequirement::HasAudio, "audio");
    }

    if (!audio_file) {
        if (cancel_flag && cancel_flag->load()) {
            return ItemResult{ItemOutcome::Cancelled, safe_title, "", {}};
        }
        emit_log(callbacks, LogLevel::Error, "Falha ao baixar stream de áudio: " + safe_title);
        return ItemResult{ItemOutcome::FailedAudio, safe_title, "áudio", {}};
    }

    // 3) Merge MKV + metadados + validação + publicação atômica
    emit_progress(callbacks, identity.item_id, safe_title, "merge", -1.0);
    auto merge_dir = ScopedOutputTempDir::create(output_dir, identity.item_id + "-merge", &tmp_err);
    if (!merge_dir) {
        emit_log(callbacks, LogLevel::Error, tmp_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "temporário de saída", {}};
    }
    auto merge_file = merge_dir->path() / "merge.mkv";

    std::vector<std::string> ff_args = {
        "-y", "-loglevel", "error",
        "-i", video_file->string(),
        "-i", audio_file->string(),
        "-map", "0:v:0",
        "-map", "1:a:0",
        "-c", "copy"
    };
    append_source_metadata_args(ff_args, identity);
    append_audio_metadata_args(ff_args, OutputMediaType::Video, selected_lang, config.locale);
    ff_args.push_back("-f");
    ff_args.push_back("matroska");
    ff_args.push_back(merge_file.string());

    auto ff_res = run_process(deps_.ffmpeg.path, ff_args);
    if (ff_res.exit_code != 0 || !validator_.validate_media(merge_file, ValidationRequirement::HasVideoAndAudio)) {
        emit_log(callbacks, LogLevel::Error, "Falha no merge ou na validação final: " + safe_title);
        return ItemResult{ItemOutcome::FailedMerge, safe_title, "merge", {}};
    }

    std::string move_err;
    if (!atomic_publish_file(merge_file, dest.final_path, &move_err)) {
        emit_log(callbacks, LogLevel::Error, "Falha ao publicar arquivo final: " + move_err);
        return ItemResult{ItemOutcome::FailedOutput, safe_title, "saída", {}};
    }

    emit_progress(callbacks, identity.item_id, safe_title, "validate", 100.0);
    emit_log(callbacks, LogLevel::Ok, "Concluído: " + dest.final_path.string());
    return ItemResult{ItemOutcome::Ok, safe_title, "", dest.final_path};
}

} // namespace ytdl::core
