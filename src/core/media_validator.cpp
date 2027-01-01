#include "core/media_validator.hpp"
#include "core/fs_utils.hpp"
#include "core/process_runner.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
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

std::string normalize_url(std::string_view raw) {
    std::string s = trim(raw);
    if (s.empty()) return "";
    if (auto hash = s.find('#'); hash != std::string::npos) {
        s.erase(hash);
    }
    auto scheme_end = s.find("://");
    if (scheme_end != std::string::npos) {
        auto host_start = scheme_end + 3;
        auto path_start = s.find('/', host_start);
        auto end = (path_start == std::string::npos) ? s.size() : path_start;
        for (std::size_t i = 0; i < end; ++i) {
            s[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
        }
    }
    return s;
}

std::unordered_map<std::string, std::string> normalized_tags(const nlohmann::json& obj) {
    std::unordered_map<std::string, std::string> out;
    if (!obj.is_object()) return out;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.value().is_string()) {
            out[to_lower(it.key())] = trim(it.value().get<std::string>());
        }
    }
    return out;
}

bool streams_satisfy(const nlohmann::json& data, ValidationRequirement requirement) {
    if (!data.contains("streams") || !data["streams"].is_array()) {
        return false;
    }
    bool has_audio = false;
    bool has_video = false;
    for (const auto& stream : data["streams"]) {
        if (!stream.is_object()) continue;
        std::string codec_type = to_lower(trim(stream.value("codec_type", "")));
        if (codec_type == "audio") has_audio = true;
        if (codec_type == "video") has_video = true;
    }
    switch (requirement) {
        case ValidationRequirement::HasAudio:         return has_audio;
        case ValidationRequirement::HasVideo:         return has_video;
        case ValidationRequirement::HasVideoAndAudio: return has_video && has_audio;
    }
    return false;
}

bool source_identity_matches(
    const std::unordered_map<std::string, std::string>& format_tags,
    const SourceIdentity& expected
) {
    auto get_tag = [&](const std::string& key) -> std::string {
        auto it = format_tags.find(key);
        return it != format_tags.end() ? it->second : "";
    };

    const std::string actual_id = get_tag("source_id");
    const std::string actual_url = get_tag("source_url");
    const std::string actual_extractor = get_tag("source_extractor");

    const std::string exp_id = trim(expected.item_id);
    const bool stable_expected_id = !exp_id.empty() && exp_id != "video" && exp_id != "sem_id";

    if (stable_expected_id) {
        if (actual_id != exp_id) return false;
    } else {
        if (actual_url.empty() || normalize_url(actual_url) != normalize_url(expected.url)) {
            return false;
        }
    }

    const std::string exp_ext = trim(expected.extractor);
    if (!exp_ext.empty() && to_lower(actual_extractor) != to_lower(exp_ext)) {
        return false;
    }
    return true;
}

bool contains_preferred_audio(
    const std::unordered_map<std::string, std::string>& format_tags,
    const nlohmann::json& data,
    const LocaleMeta& locale
) {
    std::unordered_set<std::string> accepted;
    for (const auto& code : locale.audio_priority) {
        std::string norm = to_lower(code);
        accepted.insert(norm);
        std::string underscored = norm;
        std::replace(underscored.begin(), underscored.end(), '-', '_');
        accepted.insert(underscored);
    }
    if (!locale.audio_iso639_2.empty()) {
        accepted.insert(to_lower(locale.audio_iso639_2));
    }

    std::string expected_title_prefix = to_lower(locale.audio_track_title);
    if (auto paren = expected_title_prefix.find('('); paren != std::string::npos) {
        expected_title_prefix = trim(expected_title_prefix.substr(0, paren));
    }

    auto check_tags = [&](const std::unordered_map<std::string, std::string>& tags) -> bool {
        auto get = [&](const std::string& k) {
            auto it = tags.find(k);
            return it != tags.end() ? to_lower(it->second) : "";
        };

        std::string lang = get("language");
        std::string audio_lang = get("audio_language");
        std::replace(audio_lang.begin(), audio_lang.end(), '_', '-');
        std::string title = get("title");

        if (!lang.empty() && accepted.contains(lang)) return true;
        if (!audio_lang.empty() && accepted.contains(audio_lang)) return true;
        if (!expected_title_prefix.empty() && !title.empty() &&
            title.rfind(expected_title_prefix, 0) == 0) {
            return true;
        }
        return false;
    };

    if (check_tags(format_tags)) return true;
    if (data.contains("streams") && data["streams"].is_array()) {
        for (const auto& stream : data["streams"]) {
            if (stream.is_object() && stream.contains("tags")) {
                if (check_tags(normalized_tags(stream["tags"]))) {
                    return true;
                }
            }
        }
    }
    return false;
}

std::string file_signature(const std::filesystem::path& file) {
    std::error_code ec;
    auto size = std::filesystem::file_size(file, ec);
    if (ec || size == 0) return "";
    auto mtime = std::filesystem::last_write_time(file, ec);
    if (ec) return "";
    auto ticks = mtime.time_since_epoch().count();
    return std::to_string(size) + ":" + std::to_string(ticks);
}

bool ends_with_ci(std::string_view text, std::string_view suffix) {
    if (suffix.size() > text.size()) return false;
    std::string tail = to_lower(text.substr(text.size() - suffix.size()));
    return tail == suffix;
}

} // namespace

MediaValidator::MediaValidator(std::filesystem::path ffprobe_path)
    : ffprobe_path_(std::move(ffprobe_path)) {}

ValidationRequirement MediaValidator::requirement_for(OutputMediaType media_type) {
    return media_type == OutputMediaType::Audio
               ? ValidationRequirement::HasAudio
               : ValidationRequirement::HasVideoAndAudio;
}

bool MediaValidator::is_generated_sidecar(const std::filesystem::path& candidate) {
    static constexpr std::array<std::string_view, 27> kSidecars = {
        ".part", ".ytdl", ".tmp", ".temp", ".yt-dlp.err",
        ".info.json", ".live_chat.json", ".annotations.xml", ".description",
        ".jpg", ".jpeg", ".png", ".webp", ".gif", ".avif", ".bmp",
        ".vtt", ".srt", ".ass", ".ssa", ".lrc", ".ttml", ".srv1", ".srv2", ".srv3",
        ".part-frag", ".f"
    };

    std::string name = to_lower(candidate.filename().string());
    if (name.find(".part-frag") != std::string::npos) {
        return true;
    }
    for (std::string_view ext : kSidecars) {
        if (ext == ".part-frag" || ext == ".f") continue;
        if (ends_with_ci(name, ext)) {
            return true;
        }
    }
    return false;
}

std::optional<nlohmann::json> MediaValidator::probe_file(const std::filesystem::path& file) {
    std::string sig = file_signature(file);
    if (sig.empty()) {
        return std::nullopt;
    }

    const std::string key = file.string();
    if (auto it = cache_.find(key); it != cache_.end() && it->second.signature == sig) {
        return it->second.data;
    }

    auto res = run_process(
        ffprobe_path_,
        {"-v", "error", "-show_entries", "stream=codec_type:stream_tags:format_tags",
         "-of", "json", file.string()}
    );

    if (res.launch_failed || res.exit_code != 0 || res.stdout_text.empty()) {
        cache_.erase(key);
        return std::nullopt;
    }

    try {
        nlohmann::json parsed = nlohmann::json::parse(res.stdout_text);
        cache_[key] = CacheEntry{sig, parsed};
        return parsed;
    } catch (...) {
        cache_.erase(key);
        return std::nullopt;
    }
}

bool MediaValidator::validate_media(
    const std::filesystem::path& file,
    ValidationRequirement requirement
) {
    auto data = probe_file(file);
    if (!data) return false;
    return streams_satisfy(*data, requirement);
}

ExistingFileStatus MediaValidator::classify_existing(
    const std::filesystem::path& file,
    ValidationRequirement requirement,
    const SourceIdentity& expected,
    const LocaleMeta* required_locale
) {
    auto data = probe_file(file);
    if (!data) {
        return ExistingFileStatus::Collision;
    }

    nlohmann::json fmt_tags_json = nlohmann::json::object();
    if (data->contains("format") && (*data)["format"].is_object() &&
        (*data)["format"].contains("tags")) {
        fmt_tags_json = (*data)["format"]["tags"];
    }
    auto format_tags = normalized_tags(fmt_tags_json);

    if (!source_identity_matches(format_tags, expected)) {
        return ExistingFileStatus::Collision;
    }

    bool valid = streams_satisfy(*data, requirement);
    if (valid && required_locale != nullptr && !required_locale->audio_priority.empty()) {
        valid = contains_preferred_audio(format_tags, *data, *required_locale);
    }

    return valid ? ExistingFileStatus::Valid : ExistingFileStatus::SameOriginInvalid;
}

std::optional<std::filesystem::path> MediaValidator::find_generated_file(
    const std::filesystem::path& prefix,
    ValidationRequirement requirement
) {
    std::error_code ec;
    auto parent = prefix.parent_path();
    std::string prefix_name = prefix.filename().string() + ".";
    if (!std::filesystem::is_directory(parent, ec)) {
        return std::nullopt;
    }

    for (const auto& entry : std::filesystem::directory_iterator(parent, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string fname = entry.path().filename().string();
        if (fname.rfind(prefix_name, 0) != 0) continue;
        if (is_generated_sidecar(entry.path())) continue;
        if (validate_media(entry.path(), requirement)) {
            return entry.path();
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> MediaValidator::find_existing_thumbnail(
    const std::filesystem::path& base_path
) {
    static constexpr std::array<const char*, 5> kExts = {".jpg", ".jpeg", ".png", ".webp", ".avif"};
    std::error_code ec;
    for (const char* ext : kExts) {
        std::filesystem::path candidate = base_path;
        candidate += ext;
        if (std::filesystem::is_regular_file(candidate, ec) &&
            std::filesystem::file_size(candidate, ec) > 0 &&
            validate_media(candidate, ValidationRequirement::HasVideo)) {
            return candidate;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> MediaValidator::find_generated_thumbnail(
    const std::filesystem::path& prefix
) {
    static constexpr std::array<std::string_view, 5> kExts = {".jpg", ".jpeg", ".png", ".webp", ".avif"};
    std::error_code ec;
    auto parent = prefix.parent_path();
    std::string prefix_name = prefix.filename().string() + ".";
    if (!std::filesystem::is_directory(parent, ec)) {
        return std::nullopt;
    }

    for (const auto& entry : std::filesystem::directory_iterator(parent, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string fname = entry.path().filename().string();
        if (fname.rfind(prefix_name, 0) != 0) continue;
        bool is_img = false;
        for (std::string_view ext : kExts) {
            if (ends_with_ci(fname, ext)) {
                is_img = true;
                break;
            }
        }
        if (is_img && validate_media(entry.path(), ValidationRequirement::HasVideo)) {
            return entry.path();
        }
    }
    return std::nullopt;
}

DestinationResolution MediaValidator::prepare_destination(
    const std::filesystem::path& desired_path,
    OutputMediaType media_type,
    const SourceIdentity& expected,
    const LocaleMeta* required_locale,
    const ReplaceConfirmCallback& confirm_replace
) {
    DestinationResolution res;
    res.final_path = desired_path;
    const auto req = requirement_for(media_type);

    std::error_code ec;
    if (!std::filesystem::exists(desired_path, ec)) {
        res.action = DestinationResolution::Action::Proceed;
        return res;
    }

    auto status = classify_existing(desired_path, req, expected, required_locale);
    if (status == ExistingFileStatus::Valid) {
        res.action = DestinationResolution::Action::SkipExisting;
        return res;
    }
    if (status == ExistingFileStatus::SameOriginInvalid) {
        std::string reason = (required_locale != nullptr)
                                 ? "Arquivo da mesma origem existe, mas não possui áudio válido no idioma preferido."
                                 : "Arquivo da mesma origem existe, mas não passou na validação.";
        bool allow = confirm_replace ? confirm_replace(desired_path, reason) : true;
        res.action = allow ? DestinationResolution::Action::Proceed
                           : DestinationResolution::Action::SkipExisting;
        return res;
    }

    // Colisão com outro arquivo: preservar original e gerar sufixo [token]
    const std::string token = build_collision_token(expected.item_id, expected.url);
    res.warning = "Já existe outro arquivo com o mesmo título; o original será preservado.";

    for (int seq = 1; seq <= 999; ++seq) {
        auto candidate = destination_with_collision_suffix(desired_path, token, seq);
        res.final_path = candidate;

        if (!std::filesystem::exists(candidate, ec)) {
            res.action = DestinationResolution::Action::Proceed;
            return res;
        }

        auto cand_status = classify_existing(candidate, req, expected, required_locale);
        if (cand_status == ExistingFileStatus::Valid) {
            res.action = DestinationResolution::Action::SkipExisting;
            return res;
        }
        if (cand_status == ExistingFileStatus::SameOriginInvalid) {
            std::string reason = "Arquivo identificado da mesma origem existe, mas precisa ser refeito.";
            bool allow = confirm_replace ? confirm_replace(candidate, reason) : true;
            res.action = allow ? DestinationResolution::Action::Proceed
                               : DestinationResolution::Action::SkipExisting;
            return res;
        }
    }

    res.action = DestinationResolution::Action::Error;
    res.error = "Não foi possível encontrar um nome livre após 999 tentativas: " + desired_path.string();
    return res;
}

void MediaValidator::clear_cache() {
    cache_.clear();
}

} // namespace ytdl::core
