#include "core/binary_locator.hpp"
#include "core/fs_utils.hpp"
#include "core/process_runner.hpp"

#include <cstdlib>
#include <sstream>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace ytdl::core {

namespace {

std::string platform_binary_filename(const std::string& base_name) {
#ifdef _WIN32
    return base_name + ".exe";
#else
    return base_name;
#endif
}

bool is_executable_file(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
#ifdef _WIN32
    return true;
#else
    return access(path.c_str(), X_OK) == 0;
#endif
}

std::vector<std::filesystem::path> split_system_path() {
    std::vector<std::filesystem::path> dirs;
    const char* raw = std::getenv("PATH");
    if (!raw || !*raw) {
        return dirs;
    }
#ifdef _WIN32
    constexpr char delim = ';';
#else
    constexpr char delim = ':';
#endif
    std::stringstream ss(raw);
    std::string item;
    while (std::getline(ss, item, delim)) {
        if (!item.empty()) {
            dirs.emplace_back(item);
        }
    }
    return dirs;
}

std::string extract_first_line(const std::string& text) {
    auto pos = text.find_first_of("\r\n");
    return pos == std::string::npos ? text : text.substr(0, pos);
}

std::string parse_version_token(const std::string& base_name, const std::string& first_line) {
    std::istringstream iss(first_line);
    std::string w1, w2, w3;
    iss >> w1 >> w2 >> w3;
    if (base_name == "yt-dlp") {
        return w1;
    }
    if (base_name == "ffmpeg" || base_name == "ffprobe") {
        // Ex: "ffmpeg version n7.1 ..."
        return !w3.empty() ? w3 : w1;
    }
    if (base_name == "deno") {
        // Ex: "deno 2.1.4 ..."
        return !w2.empty() ? w2 : w1;
    }
    return first_line;
}

void probe_binary_version(BinaryInfo& info) {
    if (!info.available || info.path.empty()) {
        return;
    }
    std::string flag = (info.name == "ffmpeg" || info.name == "ffprobe") ? "-version" : "--version";
    auto res = run_process(info.path, {flag});
    if (!res.launch_failed && res.exit_code == 0) {
        info.functional = true;
        std::string line = extract_first_line(res.stdout_text);
        info.version = parse_version_token(info.name, line);
    }
}

} // namespace

std::filesystem::path BinaryLocator::portable_cache_bin_dir() {
#ifdef _WIN32
    if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) {
        return std::filesystem::path(local) / "YTDL-Hub" / "bin";
    }
    return current_executable_path().parent_path() / "bin";
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / "ytdl-hub" / "bin";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".local" / "share" / "ytdl-hub" / "bin";
    }
    return current_executable_path().parent_path() / "bin";
#endif
}

BinaryInfo BinaryLocator::find_binary(const std::string& base_name) {
    BinaryInfo info;
    info.name = base_name;

    const std::string filename = platform_binary_filename(base_name);
    const auto exe_dir = current_executable_path().parent_path();

    // 1. Pasta portátil/local (./bin ou mesmo diretório do executável / AppDir)
    for (const auto& dir : {exe_dir / "bin", exe_dir}) {
        auto candidate = dir / filename;
        if (is_executable_file(candidate)) {
            info.available = true;
            info.path = candidate;
            info.origin = BinaryOrigin::BundledLocal;
            return info;
        }
    }

    // 2. Cache portátil de atualizações (ex.: yt-dlp atualizado pela GUI)
    auto cache_candidate = portable_cache_bin_dir() / filename;
    if (is_executable_file(cache_candidate)) {
        info.available = true;
        info.path = cache_candidate;
        info.origin = BinaryOrigin::UserCache;
        return info;
    }

    // 3. PATH do sistema
    for (const auto& dir : split_system_path()) {
        auto candidate = dir / filename;
        if (is_executable_file(candidate)) {
            info.available = true;
            info.path = candidate;
            info.origin = BinaryOrigin::SystemPath;
            return info;
        }
    }

    return info;
}

DependencyReport BinaryLocator::inspect_all() {
    DependencyReport report;
    report.ytdlp = find_binary("yt-dlp");
    report.ffmpeg = find_binary("ffmpeg");
    report.ffprobe = find_binary("ffprobe");
    report.deno = find_binary("deno");

    probe_binary_version(report.ytdlp);
    probe_binary_version(report.ffmpeg);
    probe_binary_version(report.ffprobe);
    probe_binary_version(report.deno);
    return report;
}

} // namespace ytdl::core
