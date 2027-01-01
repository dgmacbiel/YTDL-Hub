#include "core/probe_engine.hpp"
#include "core/process_runner.hpp"
#include "core/url_parser.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace ytdl::core {

namespace {

std::string to_lower(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string trim(std::string_view value) {
    std::size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) ++start;
    std::size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    return std::string(value.substr(start, end - start));
}

std::string clean_string(const nlohmann::json& obj, const char* key, const std::string& fallback = "") {
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_string()) {
        return fallback;
    }
    std::string val = obj[key].get<std::string>();
    std::replace(val.begin(), val.end(), '\0', ' ');
    return val;
}

double json_number(const nlohmann::json& obj, const char* key, double fallback = 0.0) {
    if (!obj.is_object() || !obj.contains(key)) return fallback;
    const auto& v = obj[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) {
        try {
            return std::stod(v.get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

std::string normalize_lang_code(std::string_view raw) {
    std::string s = to_lower(trim(raw));
    std::replace(s.begin(), s.end(), '_', '-');
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c); }), s.end());
    static const std::regex kCodeRe(R"(^[a-z]{2,3}(?:-[a-z0-9]+)*$)");
    if (std::regex_match(s, kCodeRe)) {
        return s;
    }
    return "";
}

std::string infer_language(const nlohmann::json& fmt) {
    std::string combined;
    for (const char* key : {"format_note", "format", "name", "audio_track", "language", "format_id"}) {
        std::string part = clean_string(fmt, key);
        if (!part.empty()) {
            if (!combined.empty()) combined.push_back(' ');
            combined += part;
        }
    }
    std::string lowered = to_lower(combined);
    std::replace(lowered.begin(), lowered.end(), '_', '-');

    // Detecta marcações explícitas entre colchetes como [pt-br], [en-us], [es], etc.
    static const std::regex kBracketLang(R"(\[([a-z]{2,3}(?:-[a-z]{2})?)\])");
    std::smatch m;
    if (std::regex_search(lowered, m, kBracketLang)) {
        return m[1].str();
    }

    if (lowered.find("brazilian portuguese") != std::string::npos ||
        lowered.find("portuguese (brazil") != std::string::npos ||
        lowered.find("português brasileiro") != std::string::npos ||
        lowered.find("português (brasil") != std::string::npos) {
        return "pt-br";
    }
    if (lowered.find("european portuguese") != std::string::npos ||
        lowered.find("portuguese (portugal") != std::string::npos ||
        lowered.find("português europeu") != std::string::npos ||
        lowered.find("português (portugal") != std::string::npos) {
        return "pt-pt";
    }

    return normalize_lang_code(clean_string(fmt, "language"));
}

std::string codec_family(std::string_view vcodec) {
    std::string s = to_lower(vcodec);
    if (s.rfind("vp9", 0) == 0 || s.rfind("vp09", 0) == 0) return "vp9";
    if (s.rfind("av01", 0) == 0 || s.rfind("av1", 0) == 0) return "av1";
    if (s.rfind("avc", 0) == 0 || s.rfind("h264", 0) == 0 || s.rfind("x264", 0) == 0) return "h264";
    if (s.empty() || s == "none") return "";
    auto dot = s.find('.');
    return dot == std::string::npos ? s : s.substr(0, dot);
}

int language_priority(const LocaleMeta& locale, const std::string& lang) {
    const int n = static_cast<int>(locale.audio_priority.size());
    for (int i = 0; i < n; ++i) {
        if (to_lower(locale.audio_priority[static_cast<std::size_t>(i)]) == lang) {
            return n - i; // primeiro da lista tem maior prioridade
        }
    }
    return -1;
}

std::string format_language_label(const std::string& code) {
    if (code == "pt-br") return "pt-BR";
    if (code == "en-us") return "en-US";
    if (code == "es-es") return "es-ES";
    return code;
}

using AudioQualityKey = std::tuple<
    int,    // language priority
    int,    // audio_only
    double, // language_preference
    double, // source_preference
    double, // quality
    double, // audio_channels
    double, // abr
    double, // tbr
    double, // asr
    double, // filesize
    int     // tie-breaker position
>;

AudioQualityKey make_audio_key(
    const nlohmann::json& fmt,
    int lang_prio,
    int audio_only,
    int position = 0
) {
    double fsize = json_number(fmt, "filesize", 0.0);
    if (fsize <= 0.0) fsize = json_number(fmt, "filesize_approx", 0.0);

    return AudioQualityKey{
        lang_prio,
        audio_only,
        json_number(fmt, "language_preference", -1000.0),
        json_number(fmt, "source_preference", -1000.0),
        json_number(fmt, "quality", -1000.0),
        json_number(fmt, "audio_channels", 0.0),
        json_number(fmt, "abr", 0.0),
        json_number(fmt, "tbr", 0.0),
        json_number(fmt, "asr", 0.0),
        fsize,
        position
    };
}

std::string resolve_playlist_entry_url(const nlohmann::json& entry) {
    for (const char* key : {"webpage_url", "original_url", "url"}) {
        std::string val = clean_string(entry, key);
        if (val.rfind("http://", 0) == 0 || val.rfind("https://", 0) == 0) {
            return val;
        }
    }
    std::string ext = to_lower(clean_string(entry, "extractor_key"));
    if (ext.empty()) ext = to_lower(clean_string(entry, "extractor"));
    std::string id = clean_string(entry, "id");
    if (ext.rfind("youtube", 0) == 0 && !id.empty()) {
        return "https://www.youtube.com/watch?v=" + id;
    }
    return "";
}

void flatten_playlist_entries(
    const nlohmann::json& entries_json,
    std::vector<PlaylistEntryInfo>& out
) {
    if (!entries_json.is_array()) return;
    for (const auto& entry : entries_json) {
        if (!entry.is_object()) continue;
        if (entry.contains("entries") && entry["entries"].is_array()) {
            flatten_playlist_entries(entry["entries"], out);
            continue;
        }
        PlaylistEntryInfo info;
        info.url = resolve_playlist_entry_url(entry);
        info.title = clean_string(entry, "title", "sem_titulo");
        info.extractor = clean_string(entry, "extractor_key");
        if (info.extractor.empty()) info.extractor = clean_string(entry, "extractor");
        info.item_id = clean_string(entry, "id", "sem_id");

        // Coleta URLs de thumbnails ordenadas por área/preferência
        std::vector<std::tuple<double, double, std::string>> thumbs;
        if (entry.contains("thumbnails") && entry["thumbnails"].is_array()) {
            for (const auto& th : entry["thumbnails"]) {
                if (!th.is_object()) continue;
                std::string u = clean_string(th, "url");
                if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0) {
                    double area = json_number(th, "width", 0.0) * json_number(th, "height", 0.0);
                    double pref = json_number(th, "preference", 0.0);
                    thumbs.emplace_back(area, pref, u);
                }
            }
        }
        std::string single_thumb = clean_string(entry, "thumbnail");
        if (single_thumb.rfind("http://", 0) == 0 || single_thumb.rfind("https://", 0) == 0) {
            thumbs.emplace_back(0.0, -1.0, single_thumb);
        }
        std::sort(thumbs.begin(), thumbs.end(),
                  [](const auto& a, const auto& b) { return a > b; });
        for (const auto& [area, pref, u] : thumbs) {
            info.thumbnail_urls.push_back(u);
        }

        out.push_back(std::move(info));
    }
}

} // namespace

ProbeEngine::ProbeEngine(DependencyReport deps) : deps_(std::move(deps)) {}

std::vector<std::string> ProbeEngine::build_base_args(YtdlpProfile profile, bool with_progress) const {
    std::vector<std::string> args = {
        "--no-update",
        "--remote-components", "ejs:github"
    };
    if (profile == YtdlpProfile::Media) {
        args.push_back("--extractor-args");
        args.push_back("youtube:player_client=all");
    }
    if (deps_.deno.functional) {
        args.push_back("--js-runtimes");
        args.push_back("deno");
    }
    if (deps_.ffmpeg.functional && !deps_.ffmpeg.path.empty()) {
        args.push_back("--ffmpeg-location");
        args.push_back(deps_.ffmpeg.path.parent_path().string());
    }
    args.push_back("--quiet");
    args.push_back("--no-warnings");
    if (with_progress) {
        args.push_back("--progress");
        args.push_back("--newline");
    }
    return args;
}

YtdlpRunResult ProbeEngine::run_ytdlp(
    YtdlpProfile profile,
    const std::vector<std::string>& extra_args,
    bool with_progress,
    const std::function<void(const std::string&)>& on_stdout_line,
    const std::function<void(const std::string&)>& on_stderr_line,
    std::atomic<bool>* cancel_flag
) const {
    auto args = build_base_args(profile, with_progress);
    args.insert(args.end(), extra_args.begin(), extra_args.end());

    ProcessOptions opts;
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    opts.on_stdout_line = on_stdout_line;
    opts.on_stderr_line = on_stderr_line;
    opts.cancel_flag = cancel_flag;

    auto proc = run_process(deps_.ytdlp.path, args, opts);

    YtdlpRunResult out;
    out.exit_code = proc.exit_code;
    out.stdout_text = std::move(proc.stdout_text);
    out.stderr_text = std::move(proc.stderr_text);
    out.cancelled = proc.cancelled;
    if (proc.launch_failed && out.stderr_text.empty()) {
        out.stderr_text = proc.launch_error;
    }
    return out;
}

std::optional<ProbeSummary> ProbeEngine::probe_input(
    std::string_view url,
    std::string* error_out,
    std::atomic<bool>* cancel_flag
) const {
    YtdlpProfile profile = is_probable_direct_youtube_url(url)
                               ? YtdlpProfile::Media
                               : YtdlpProfile::Probe;

    auto res = run_ytdlp(profile, {"--flat-playlist", "-J", std::string(url)}, false, nullptr, nullptr, cancel_flag);
    if (res.cancelled) {
        if (error_out) *error_out = "Operação cancelada.";
        return std::nullopt;
    }
    if (res.exit_code != 0 || res.stdout_text.empty()) {
        if (error_out) {
            *error_out = !res.stderr_text.empty()
                             ? res.stderr_text
                             : ("yt-dlp falhou ao analisar a URL (código " + std::to_string(res.exit_code) + ")");
        }
        return std::nullopt;
    }

    nlohmann::json data;
    try {
        data = nlohmann::json::parse(res.stdout_text);
    } catch (const std::exception& exc) {
        if (error_out) *error_out = std::string("JSON inválido do yt-dlp: ") + exc.what();
        return std::nullopt;
    }

    ProbeSummary summary;
    std::string type_field = clean_string(data, "_type");
    bool has_entries_arr = data.contains("entries") && data["entries"].is_array();
    summary.is_playlist = (type_field == "playlist" || type_field == "multi_video" || has_entries_arr);
    summary.title = clean_string(data, "title", "video");
    summary.extractor = clean_string(data, "extractor_key");
    if (summary.extractor.empty()) summary.extractor = clean_string(data, "extractor");
    summary.item_id = clean_string(data, "id", "video");

    if (data.contains("formats") && data["formats"].is_array()) {
        for (const auto& f : data["formats"]) {
            if (f.is_object()) {
                summary.has_formats = true;
                break;
            }
        }
    }

    std::string ext_lower = to_lower(summary.extractor);
    summary.reusable = summary.has_formats &&
                       (profile == YtdlpProfile::Media || ext_lower.rfind("youtube", 0) != 0);

    if (summary.is_playlist) {
        flatten_playlist_entries(data["entries"], summary.entries);
        summary.playlist_count = static_cast<int>(summary.entries.size());
        if (summary.playlist_count == 0) {
            if (error_out) *error_out = "A playlist/página não contém entradas utilizáveis.";
            return std::nullopt;
        }
    } else {
        summary.playlist_count = 1;
    }

    summary.raw_json = std::move(data);
    return summary;
}

MediaFormatsAnalysis ProbeEngine::analyze_media_formats(
    std::string_view video_url,
    DownloadMode mode,
    AudioPreference audio_pref,
    const LocaleMeta& locale,
    AnalysisProfile analysis_profile,
    const nlohmann::json* reusable_metadata,
    std::atomic<bool>* cancel_flag
) const {
    MediaFormatsAnalysis out;
    nlohmann::json metadata;

    if (reusable_metadata != nullptr && reusable_metadata->is_object()) {
        metadata = *reusable_metadata;
    } else {
        auto res = run_ytdlp(YtdlpProfile::Media, {"--no-playlist", "-J", std::string(video_url)},
                             false, nullptr, nullptr, cancel_flag);
        if (res.cancelled) {
            out.error = "Operação cancelada.";
            return out;
        }
        if (res.exit_code != 0 || res.stdout_text.empty()) {
            out.error = !res.stderr_text.empty()
                            ? res.stderr_text
                            : ("Falha ao consultar formatos (código " + std::to_string(res.exit_code) + ")");
            return out;
        }
        try {
            metadata = nlohmann::json::parse(res.stdout_text);
        } catch (const std::exception& exc) {
            out.error = std::string("Metadados de mídia inválidos: ") + exc.what();
            return out;
        }
    }

    const int max_height = (mode == DownloadMode::Max1080H264) ? 1080 : 0;
    std::vector<nlohmann::json> formats;
    if (metadata.contains("formats") && metadata["formats"].is_array()) {
        for (const auto& f : metadata["formats"]) {
            if (f.is_object()) formats.push_back(f);
        }
    }

    // 1) Áudio
    struct AudioItem {
        AudioQualityKey key;
        std::string format_id;
        std::string lang;
    };
    std::vector<AudioItem> preferred_audio;
    std::set<std::string> known_langs;
    int total_audio_formats = 0;

    for (const auto& fmt : formats) {
        std::string acodec = to_lower(clean_string(fmt, "acodec"));
        std::string vcodec = to_lower(clean_string(fmt, "vcodec"));
        std::string format_id = clean_string(fmt, "format_id");
        if (format_id.empty() || acodec.empty() || acodec == "none") continue;

        ++total_audio_formats;
        std::string lang = infer_language(fmt);
        if (!lang.empty()) known_langs.insert(lang);

        int prio = language_priority(locale, lang);
        if (prio > 0) {
            int audio_only = (vcodec.empty() || vcodec == "none") ? 1 : 0;
            preferred_audio.push_back(AudioItem{make_audio_key(fmt, prio, audio_only), format_id, lang});
        }
    }

    for (const auto& lang : known_langs) {
        out.detected_languages.push_back(format_language_label(lang));
    }
    out.audio_track_count = !known_langs.empty()
                                ? static_cast<int>(known_langs.size())
                                : (total_audio_formats > 0 ? 1 : 0);

    std::sort(preferred_audio.begin(), preferred_audio.end(),
              [](const AudioItem& a, const AudioItem& b) { return a.key > b.key; });

    std::unordered_set<std::string> seen_audio;
    for (const auto& item : preferred_audio) {
        if (seen_audio.insert(item.format_id).second) {
            out.audio_candidates.push_back(FormatCandidate{item.format_id, format_language_label(item.lang)});
        }
    }

    if (audio_pref == AudioPreference::PreferredLanguage &&
        out.audio_candidates.empty() && !locale.audio_priority.empty()) {
        auto recovered = recover_audio_formats_from_table(video_url, metadata, locale, cancel_flag);
        for (auto& cand : recovered) {
            if (seen_audio.insert(cand.format_id).second) {
                out.audio_candidates.push_back(std::move(cand));
            }
        }
    }

    // 2) Vídeo (somente no perfil Full)
    if (analysis_profile == AnalysisProfile::Full) {
        using VideoQualityKey = std::tuple<
            int,    // height
            int,    // is_video_only
            int,    // is_sdr
            int,    // codec_priority
            double, // fps
            double, // quality
            double, // source_preference
            double, // tbr
            double, // vbr
            double  // filesize
        >;
        using VideoProfile = std::tuple<int, int, int, int, double>;

        struct VideoItem {
            VideoQualityKey key;
            std::string format_id;
            std::string description;
            int height;
            VideoProfile profile;
        };

        std::vector<VideoItem> video_candidates;
        for (const auto& fmt : formats) {
            std::string format_id = clean_string(fmt, "format_id");
            std::string vcodec = to_lower(clean_string(fmt, "vcodec"));
            std::string acodec = to_lower(clean_string(fmt, "acodec"));
            if (format_id.empty() || vcodec.empty() || vcodec == "none") continue;

            int height = static_cast<int>(json_number(fmt, "height", 0.0));
            if (max_height > 0 && height > max_height) continue;

            std::string family = codec_family(vcodec);
            int codec_prio = 0;
            if (mode == DownloadMode::BestVP9) {
                if (family == "vp9") codec_prio = 3;
                else if (family == "av1") codec_prio = 2;
                else if (family == "h264") codec_prio = 1;
            } else {
                if (family == "h264") codec_prio = 3;
                else if (family == "vp9") codec_prio = 2;
                else if (family == "av1") codec_prio = 1;
            }

            std::string dr = to_lower(clean_string(fmt, "dynamic_range"));
            int is_sdr = (dr.empty() || dr == "sdr") ? 1 : 0;
            int is_video_only = (acodec.empty() || acodec == "none") ? 1 : 0;
            double fps = json_number(fmt, "fps", 0.0);
            double fsize = json_number(fmt, "filesize", 0.0);
            if (fsize <= 0.0) fsize = json_number(fmt, "filesize_approx", 0.0);

            VideoQualityKey qkey{
                height, is_video_only, is_sdr, codec_prio, fps,
                json_number(fmt, "quality", -1000.0),
                json_number(fmt, "source_preference", -1000.0),
                json_number(fmt, "tbr", 0.0),
                json_number(fmt, "vbr", 0.0),
                fsize
            };

            std::ostringstream desc;
            desc << format_id << " — "
                 << (height > 0 ? (std::to_string(height) + "p") : "resolução desconhecida")
                 << ", " << (!family.empty() ? family : vcodec);
            if (fps > 0.0) desc << " " << fps << " fps";
            desc << (is_video_only ? ", vídeo" : ", vídeo combinado");

            video_candidates.push_back(VideoItem{
                qkey, format_id, desc.str(), height,
                VideoProfile{height, is_video_only, is_sdr, codec_prio, fps}
            });
        }

        std::sort(video_candidates.begin(), video_candidates.end(),
                  [](const VideoItem& a, const VideoItem& b) { return a.key > b.key; });

        constexpr std::size_t kMaxVideoCandidates = 24;
        constexpr int kMaxPerHeight = 8;
        constexpr int kMaxPerProfile = 2;

        std::unordered_set<std::string> seen_video;
        std::unordered_set<std::string> selected_ids;
        std::map<int, int> height_counts;
        std::map<VideoProfile, int> profile_counts;
        std::vector<VideoItem> deferred;
        std::vector<VideoItem> second_deferred;

        for (const auto& item : video_candidates) {
            if (!seen_video.insert(item.format_id).second) continue;
            if (out.video_candidates.size() >= kMaxVideoCandidates) break;

            if (height_counts[item.height] >= kMaxPerHeight ||
                profile_counts[item.profile] >= kMaxPerProfile) {
                deferred.push_back(item);
                continue;
            }
            selected_ids.insert(item.format_id);
            out.video_candidates.push_back(FormatCandidate{item.format_id, item.description});
            height_counts[item.height]++;
            profile_counts[item.profile]++;
        }

        for (const auto& item : deferred) {
            if (out.video_candidates.size() >= kMaxVideoCandidates) break;
            if (selected_ids.contains(item.format_id)) continue;
            if (height_counts[item.height] >= kMaxPerHeight) {
                second_deferred.push_back(item);
                continue;
            }
            selected_ids.insert(item.format_id);
            out.video_candidates.push_back(FormatCandidate{item.format_id, item.description});
            height_counts[item.height]++;
        }

        for (const auto& item : second_deferred) {
            if (out.video_candidates.size() >= kMaxVideoCandidates) break;
            if (selected_ids.contains(item.format_id)) continue;
            selected_ids.insert(item.format_id);
            out.video_candidates.push_back(FormatCandidate{item.format_id, item.description});
        }
    }

    out.ok = true;
    return out;
}

std::vector<FormatCandidate> ProbeEngine::recover_audio_formats_from_table(
    std::string_view video_url,
    const nlohmann::json& metadata,
    const LocaleMeta& locale,
    std::atomic<bool>* cancel_flag
) const {
    std::vector<FormatCandidate> result;
    auto res = run_ytdlp(YtdlpProfile::Media, {"--no-playlist", "-F", std::string(video_url)},
                         false, nullptr, nullptr, cancel_flag);
    if (res.cancelled || res.exit_code != 0 || res.stdout_text.empty()) {
        return result;
    }

    std::unordered_map<std::string, nlohmann::json> fmt_map;
    if (metadata.contains("formats") && metadata["formats"].is_array()) {
        for (const auto& f : metadata["formats"]) {
            if (f.is_object()) {
                std::string id = clean_string(f, "format_id");
                if (!id.empty()) fmt_map[id] = f;
            }
        }
    }

    struct Found {
        AudioQualityKey key;
        std::string format_id;
        std::string lang;
    };
    std::vector<Found> found;

    static const std::regex kIdRe(R"(^\s*(\S+)\s+)");
    static const std::regex kBracketLang(R"(\[([a-zA-Z]{2,3}(?:-[a-zA-Z]{2})?)\])");

    std::istringstream iss(res.stdout_text);
    std::string line;
    int pos = 0;
    while (std::getline(iss, line)) {
        ++pos;
        std::smatch id_m;
        if (!std::regex_search(line, id_m, kIdRe)) continue;

        std::smatch lang_m;
        if (!std::regex_search(line, lang_m, kBracketLang)) continue;

        std::string lang = to_lower(lang_m[1].str());
        int prio = language_priority(locale, lang);
        if (prio <= 0) continue;

        std::string format_id = id_m[1].str();
        nlohmann::json fmt = nlohmann::json::object();
        if (auto it = fmt_map.find(format_id); it != fmt_map.end()) {
            fmt = it->second;
            std::string acodec = to_lower(clean_string(fmt, "acodec"));
            if (acodec.empty() || acodec == "none") continue;
        }

        std::string vcodec = to_lower(clean_string(fmt, "vcodec"));
        std::string lower_line = to_lower(line);
        int audio_only = ((!fmt.empty() && (vcodec.empty() || vcodec == "none")) ||
                          (fmt.empty() && lower_line.find("audio only") != std::string::npos))
                             ? 1
                             : 0;
        found.push_back(Found{make_audio_key(fmt, prio, audio_only, pos), format_id, lang});
    }

    std::sort(found.begin(), found.end(),
              [](const Found& a, const Found& b) { return a.key > b.key; });

    std::unordered_set<std::string> seen;
    for (const auto& item : found) {
        if (seen.insert(item.format_id).second) {
            result.push_back(FormatCandidate{item.format_id, format_language_label(item.lang)});
        }
    }
    return result;
}

} // namespace ytdl::core
