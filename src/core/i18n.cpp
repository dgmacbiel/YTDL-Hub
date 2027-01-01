#include "core/i18n.hpp"
#include "core/fs_utils.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ytdl::core {

namespace {

std::string to_lower(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string normalize_locale_tag(std::string_view raw) {
    std::string s(raw);
    // Remove encoding/modifier como ".UTF-8" ou "@euro"
    if (auto dot = s.find('.'); dot != std::string::npos) s.erase(dot);
    if (auto at = s.find('@'); at != std::string::npos) s.erase(at);
    std::replace(s.begin(), s.end(), '_', '-');
    return s;
}

void flatten_json(
    const nlohmann::json& node,
    const std::string& prefix,
    std::unordered_map<std::string, std::string>& out
) {
    if (!node.is_object()) {
        return;
    }
    for (auto it = node.begin(); it != node.end(); ++it) {
        if (prefix.empty() && it.key() == "meta") {
            continue;
        }
        std::string key = prefix.empty() ? it.key() : (prefix + "." + it.key());
        if (it.value().is_string()) {
            out[key] = it.value().get<std::string>();
        } else if (it.value().is_object()) {
            flatten_json(it.value(), key, out);
        }
    }
}

bool read_meta(const nlohmann::json& data, LocaleMeta& meta) {
    if (!data.contains("meta") || !data["meta"].is_object()) {
        return false;
    }
    const auto& m = data["meta"];
    meta.code = m.value("code", "");
    meta.name = m.value("name", meta.code);
    meta.audio_iso639_2 = m.value("audio_iso639_2", "");
    meta.audio_track_title = m.value("audio_track_title", meta.name);
    meta.audio_priority.clear();
    if (m.contains("audio_priority") && m["audio_priority"].is_array()) {
        for (const auto& item : m["audio_priority"]) {
            if (item.is_string()) {
                meta.audio_priority.push_back(to_lower(item.get<std::string>()));
            }
        }
    }
    return !meta.code.empty();
}

} // namespace

std::filesystem::path I18n::locate_locales_dir() {
    std::error_code ec;
    if (const char* env_dir = std::getenv("YTDL_HUB_LOCALES"); env_dir && *env_dir) {
        std::filesystem::path p(env_dir);
        if (std::filesystem::is_directory(p, ec)) {
            return p;
        }
    }

    auto exe_dir = current_executable_path().parent_path();
    std::vector<std::filesystem::path> candidates = {
        exe_dir / "locales",
        exe_dir.parent_path() / "share" / "ytdl-hub" / "locales",
        exe_dir.parent_path() / "locales",
        std::filesystem::current_path() / "locales"
    };

    for (const auto& candidate : candidates) {
        if (std::filesystem::is_directory(candidate, ec)) {
            return candidate;
        }
    }
    return std::filesystem::current_path() / "locales";
}

std::string I18n::detect_system_locale() {
#ifdef _WIN32
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 0) {
        std::string out;
        for (wchar_t ch : name) {
            if (ch == L'\0') break;
            out.push_back(static_cast<char>(ch));
        }
        return normalize_locale_tag(out);
    }
    return "en-US";
#else
    for (const char* var : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        if (const char* val = std::getenv(var); val && *val) {
            std::string norm = normalize_locale_tag(val);
            if (!norm.empty() && norm != "C" && norm != "POSIX") {
                return norm;
            }
        }
    }
    return "en-US";
#endif
}

bool I18n::init(const std::filesystem::path& locales_dir) {
    locales_dir_ = locales_dir.empty() ? locate_locales_dir() : locales_dir;
    available_.clear();
    locale_files_.clear();

    std::error_code ec;
    if (std::filesystem::is_directory(locales_dir_, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(locales_dir_, ec)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".json") {
                continue;
            }
            std::ifstream fh(entry.path());
            if (!fh) continue;
            try {
                nlohmann::json data;
                fh >> data;
                LocaleMeta meta;
                if (read_meta(data, meta)) {
                    locale_files_[to_lower(meta.code)] = entry.path();
                    available_.push_back(std::move(meta));
                }
            } catch (...) {
                // Ignora arquivo JSON inválido para não impedir inicialização.
            }
        }
    }

    std::sort(available_.begin(), available_.end(),
              [](const LocaleMeta& a, const LocaleMeta& b) { return a.code < b.code; });

    return set_language("system");
}

std::string I18n::resolve_locale_code(std::string_view requested) const {
    std::string target = (requested.empty() || requested == "system")
                             ? detect_system_locale()
                             : normalize_locale_tag(requested);
    std::string lower_target = to_lower(target);

    if (locale_files_.contains(lower_target)) {
        return lower_target;
    }

    // Match por prefixo de idioma (ex: "pt-PT" ou "pt" -> "pt-BR").
    auto dash = lower_target.find('-');
    std::string base = (dash == std::string::npos) ? lower_target : lower_target.substr(0, dash);
    for (const auto& meta : available_) {
        std::string lower_code = to_lower(meta.code);
        if (lower_code == base || lower_code.rfind(base + "-", 0) == 0) {
            return lower_code;
        }
    }

    if (locale_files_.contains("en-us")) {
        return "en-us";
    }
    if (!available_.empty()) {
        return to_lower(available_.front().code);
    }
    return "";
}

bool I18n::load_locale_file(const std::filesystem::path& path) {
    std::ifstream fh(path);
    if (!fh) {
        return false;
    }
    try {
        nlohmann::json data;
        fh >> data;
        LocaleMeta meta;
        if (!read_meta(data, meta)) {
            return false;
        }
        std::unordered_map<std::string, std::string> flat;
        flatten_json(data, "", flat);
        active_meta_ = std::move(meta);
        strings_ = std::move(flat);
        return true;
    } catch (...) {
        return false;
    }
}

bool I18n::set_language(std::string_view preference) {
    preference_ = preference.empty() ? "system" : std::string(preference);
    std::string resolved = resolve_locale_code(preference_);
    if (resolved.empty()) {
        return false;
    }
    auto it = locale_files_.find(resolved);
    if (it == locale_files_.end()) {
        return false;
    }
    return load_locale_file(it->second);
}

std::string I18n::t(std::string_view key) const {
    auto it = strings_.find(std::string(key));
    if (it != strings_.end()) {
        return it->second;
    }
    return std::string(key);
}

std::string I18n::tf(
    std::string_view key,
    const std::unordered_map<std::string, std::string>& vars
) const {
    std::string text = t(key);
    for (const auto& [name, val] : vars) {
        std::string needle = "{" + name + "}";
        std::size_t pos = 0;
        while ((pos = text.find(needle, pos)) != std::string::npos) {
            text.replace(pos, needle.size(), val);
            pos += val.size();
        }
    }
    return text;
}

} // namespace ytdl::core
