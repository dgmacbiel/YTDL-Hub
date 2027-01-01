#include "core/url_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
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
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
        ++start;
    }
    std::size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return std::string(value.substr(start, end - start));
}

std::string strip_surrounding_quotes(std::string_view value) {
    std::string s = trim(value);
    if (s.size() >= 2 && s.front() == s.back() && (s.front() == '\'' || s.front() == '"')) {
        return trim(std::string_view(s).substr(1, s.size() - 2));
    }
    return s;
}

std::filesystem::path expand_tilde(const std::string& raw) {
    if (raw == "~" || raw.rfind("~/", 0) == 0) {
        if (const char* home = std::getenv("HOME"); home && *home) {
            if (raw == "~") return std::filesystem::path(home);
            return std::filesystem::path(home) / raw.substr(2);
        }
    }
    return std::filesystem::path(raw);
}

std::optional<std::string> normalize_input_url(std::string_view token) {
    static const std::regex kSchemeRe(R"(^[Hh][Tt][Tt][Pp][Ss]?://)");
    static const std::regex kDomainRe(R"(^[A-Za-z0-9.-]+\.[A-Za-z]{2,}(/|$))");

    std::string cleaned = strip_surrounding_quotes(token);
    if (cleaned.empty()) {
        return std::nullopt;
    }
    if (std::regex_search(cleaned, kSchemeRe)) {
        return cleaned;
    }
    if (std::regex_search(cleaned, kDomainRe)) {
        return "https://" + cleaned;
    }
    return std::nullopt;
}

std::vector<std::string> split_tokens(std::string_view text) {
    std::vector<std::string> tokens;
    std::string current;
    for (unsigned char ch : text) {
        if (std::isspace(ch) || ch == ',') {
            if (!current.empty()) {
                tokens.push_back(std::move(current));
                current.clear();
            }
        } else {
            current.push_back(static_cast<char>(ch));
        }
    }
    if (!current.empty()) {
        tokens.push_back(std::move(current));
    }
    return tokens;
}

} // namespace

ParsedUrlsResult parse_input_urls(const std::vector<std::string>& raw_inputs) {
    ParsedUrlsResult result;
    std::unordered_set<std::string> seen;

    auto add_candidate = [&](const std::string& token) {
        auto normalized = normalize_input_url(token);
        if (!normalized) {
            result.warnings.push_back("Entrada ignorada (não parece URL válida): " + token);
            return;
        }
        if (seen.insert(*normalized).second) {
            result.urls.push_back(std::move(*normalized));
        }
    };

    for (const auto& raw : raw_inputs) {
        std::string cleaned = strip_surrounding_quotes(raw);
        if (cleaned.empty()) {
            continue;
        }

        std::filesystem::path maybe_file = expand_tilde(cleaned);
        std::error_code ec;
        if (std::filesystem::is_regular_file(maybe_file, ec)) {
            std::ifstream fh(maybe_file);
            if (!fh) {
                result.warnings.push_back("Falha ao ler o arquivo: " + maybe_file.string());
                continue;
            }
            std::string line;
            while (std::getline(fh, line)) {
                std::string trimmed = trim(line);
                if (trimmed.empty() || trimmed.front() == '#') {
                    continue;
                }
                for (const auto& part : split_tokens(trimmed)) {
                    add_candidate(part);
                }
            }
        } else {
            for (const auto& part : split_tokens(cleaned)) {
                add_candidate(part);
            }
        }
    }

    return result;
}

bool is_probable_direct_youtube_url(std::string_view url) {
    std::string lower = to_lower(url);
    if (lower.find("youtube.com/") == std::string::npos &&
        lower.find("youtu.be/") == std::string::npos) {
        return false;
    }
    if (lower.find("/playlist") != std::string::npos ||
        lower.find("list=") != std::string::npos) {
        return false;
    }
    return lower.find("youtube.com/watch?v=") != std::string::npos ||
           lower.find("youtu.be/") != std::string::npos ||
           lower.find("youtube.com/shorts/") != std::string::npos ||
           lower.find("youtube.com/live/") != std::string::npos ||
           lower.find("youtube.com/embed/") != std::string::npos;
}

bool is_video_in_playlist_url(std::string_view url) {
    std::string lower = to_lower(url);
    return lower.find("youtube.com/watch?") != std::string::npos &&
           lower.find("v=") != std::string::npos &&
           lower.find("list=") != std::string::npos;
}

std::string strip_playlist_params_from_url(std::string_view url) {
    auto hash_pos = url.find('#');
    std::string_view without_fragment = (hash_pos == std::string_view::npos) ? url : url.substr(0, hash_pos);

    auto q_pos = without_fragment.find('?');
    if (q_pos == std::string_view::npos) {
        return std::string(without_fragment);
    }

    std::string base(without_fragment.substr(0, q_pos));
    std::string_view query = without_fragment.substr(q_pos + 1);

    std::string rebuilt_query;
    std::size_t start = 0;
    while (start <= query.size()) {
        std::size_t amp = query.find('&', start);
        std::string_view pair = (amp == std::string_view::npos)
                                    ? query.substr(start)
                                    : query.substr(start, amp - start);
        if (!pair.empty()) {
            auto eq = pair.find('=');
            std::string_view key = (eq == std::string_view::npos) ? pair : pair.substr(0, eq);
            if (key != "list" && key != "index" && key != "start_radio") {
                if (!rebuilt_query.empty()) rebuilt_query.push_back('&');
                rebuilt_query.append(pair);
            }
        }
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }

    if (rebuilt_query.empty()) {
        return base;
    }
    return base + "?" + rebuilt_query;
}

std::optional<std::string> extract_playlist_id_from_url(std::string_view url) {
    auto hash_pos = url.find('#');
    std::string_view without_fragment = (hash_pos == std::string_view::npos) ? url : url.substr(0, hash_pos);
    auto q_pos = without_fragment.find('?');
    if (q_pos == std::string_view::npos) {
        return std::nullopt;
    }

    std::string_view query = without_fragment.substr(q_pos + 1);
    std::size_t start = 0;
    while (start <= query.size()) {
        std::size_t amp = query.find('&', start);
        std::string_view pair = (amp == std::string_view::npos)
                                    ? query.substr(start)
                                    : query.substr(start, amp - start);
        auto eq = pair.find('=');
        if (eq != std::string_view::npos) {
            std::string_view key = pair.substr(0, eq);
            std::string_view val = pair.substr(eq + 1);
            if (key == "list" && !val.empty()) {
                return std::string(val);
            }
        }
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }
    return std::nullopt;
}

bool is_youtube_item(std::string_view extractor, std::string_view url) {
    std::string ext = to_lower(extractor);
    std::string u = to_lower(url);
    return ext.rfind("youtube", 0) == 0 ||
           u.find("youtube.com/") != std::string::npos ||
           u.find("youtu.be/") != std::string::npos;
}

} // namespace ytdl::core
