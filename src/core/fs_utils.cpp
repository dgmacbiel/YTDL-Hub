#include "core/fs_utils.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <random>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace ytdl::core {

namespace {

constexpr bool is_invalid_filename_char(unsigned char ch) {
    if (ch < 0x20 || ch == 0x7F) {
        return true;
    }
    switch (ch) {
        case '/': case ':': case '*': case '?':
        case '"': case '<': case '>': case '|': case '\\':
            return true;
        default:
            return false;
    }
}

std::string trim_spaces_and_dots(std::string text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '.')) {
        text.erase(text.begin());
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '.')) {
        text.pop_back();
    }
    return text;
}

std::string clean_component(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    bool prev_space = false;

    for (unsigned char ch : input) {
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
            continue;
        }
        if (is_invalid_filename_char(ch)) {
            continue;
        }
        out.push_back(static_cast<char>(ch));
        prev_space = false;
    }
    return trim_spaces_and_dots(std::move(out));
}

// Trunca uma string UTF-8 garantindo que não corte no meio de um caractere multibyte.
std::string truncate_utf8_bytes(const std::string& text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return text;
    }
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    std::string truncated = text.substr(0, cut);
    while (!truncated.empty() && (truncated.back() == ' ' || truncated.back() == '.')) {
        truncated.pop_back();
    }
    return truncated;
}

// Implementação compacta de SHA-256 em C++ puro para manter compatibilidade
// exata com o collision-token (12 hex chars) do baixar_midias_yt_dlp.sh.
std::string sha256_hex_prefix12(std::string_view input) {
    static constexpr std::array<std::uint32_t, 64> k = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };

    auto rotr = [](std::uint32_t x, std::uint32_t n) { return (x >> n) | (x << (32 - n)); };

    std::uint32_t h[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };

    std::vector<std::uint8_t> msg(input.begin(), input.end());
    std::uint64_t bit_len = static_cast<std::uint64_t>(msg.size()) * 8ULL;
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) {
        msg.push_back(0x00);
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFF));
    }

    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        std::uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            std::size_t idx = chunk + static_cast<std::size_t>(i) * 4;
            w[i] = (static_cast<std::uint32_t>(msg[idx]) << 24) |
                   (static_cast<std::uint32_t>(msg[idx + 1]) << 16) |
                   (static_cast<std::uint32_t>(msg[idx + 2]) << 8) |
                   static_cast<std::uint32_t>(msg[idx + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];

        for (int i = 0; i < 64; ++i) {
            std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            std::uint32_t ch = (e & f) ^ ((~e) & g);
            std::uint32_t temp1 = hh + S1 + ch + k[static_cast<std::size_t>(i)] + w[i];
            std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            std::uint32_t temp2 = S0 + maj;

            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }

        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (int i = 0; i < 2; ++i) {
        oss << std::setw(8) << h[i];
    }
    return oss.str().substr(0, 12);
}

std::string random_hex(std::size_t length) {
    static constexpr char hex[] = "0123456789abcdef";
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<std::size_t> dist(0, 15);
    std::string out;
    out.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        out.push_back(hex[dist(gen)]);
    }
    return out;
}

} // namespace

std::string sanitize_path_component(
    std::string_view value,
    std::string_view fallback,
    std::size_t max_bytes
) {
    max_bytes = std::clamp<std::size_t>(max_bytes, 1, 240);

    std::string safe_fallback = clean_component(fallback);
    if (safe_fallback.empty() || safe_fallback == "." || safe_fallback == "..") {
        safe_fallback = "item";
    }

    std::string cleaned = clean_component(value);
    if (cleaned.empty() || cleaned == "." || cleaned == "..") {
        cleaned = safe_fallback;
    }

    cleaned = truncate_utf8_bytes(cleaned, max_bytes);
    if (cleaned.empty() || cleaned == "." || cleaned == "..") {
        cleaned = truncate_utf8_bytes(safe_fallback, max_bytes);
        if (cleaned.empty()) {
            cleaned = "item";
        }
    }
    return cleaned;
}

std::string build_collision_token(
    std::string_view item_id,
    std::string_view item_url
) {
    if (!item_id.empty() && item_id != "video" && item_id != "sem_id") {
        return sanitize_path_component(item_id, "item", 48);
    }
    return sha256_hex_prefix12(item_url);
}

std::filesystem::path destination_with_collision_suffix(
    const std::filesystem::path& destination,
    std::string_view token,
    int sequence
) {
    std::filesystem::path dir = destination.parent_path();
    std::string stem = destination.stem().string();
    std::string ext = destination.extension().string();

    std::string suffix = " [" + std::string(token) + "]";
    if (sequence > 1) {
        suffix += " (" + std::to_string(sequence) + ")";
    }

    std::size_t reserved = suffix.size() + ext.size();
    std::size_t available = reserved < 240 ? (240 - reserved) : 1;
    std::string safe_stem = sanitize_path_component(stem, "arquivo", available);

    return dir / (safe_stem + suffix + ext);
}

std::filesystem::path default_downloads_dir() {
#ifdef _WIN32
    if (const char* profile = std::getenv("USERPROFILE"); profile && *profile) {
        return std::filesystem::path(profile) / "Downloads";
    }
#else
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / "Downloads";
    }
#endif
    return std::filesystem::current_path();
}

std::filesystem::path current_executable_path() {
#ifdef _WIN32
    std::wstring buf(MAX_PATH, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    buf.resize(len);
    return std::filesystem::path(buf);
#else
    std::error_code ec;
    auto path = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !path.empty()) {
        return path;
    }
    return std::filesystem::current_path();
#endif
}

ScopedOutputTempDir::ScopedOutputTempDir(std::filesystem::path path)
    : path_(std::move(path)) {}

ScopedOutputTempDir::~ScopedOutputTempDir() {
    cleanup();
}

ScopedOutputTempDir::ScopedOutputTempDir(ScopedOutputTempDir&& other) noexcept
    : path_(std::move(other.path_)) {
    other.path_.clear();
}

ScopedOutputTempDir& ScopedOutputTempDir::operator=(ScopedOutputTempDir&& other) noexcept {
    if (this != &other) {
        cleanup();
        path_ = std::move(other.path_);
        other.path_.clear();
    }
    return *this;
}

void ScopedOutputTempDir::cleanup() noexcept {
    if (!path_.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        path_.clear();
    }
}

std::optional<ScopedOutputTempDir> ScopedOutputTempDir::create(
    const std::filesystem::path& base_output_dir,
    std::string_view label,
    std::string* error_out
) {
    std::string safe_label = sanitize_path_component(label, "tmp", 32);
    std::error_code ec;
    std::filesystem::create_directories(base_output_dir, ec);
    if (ec) {
        if (error_out) *error_out = ec.message();
        return std::nullopt;
    }

    for (int attempt = 0; attempt < 32; ++attempt) {
        auto candidate = base_output_dir / (".ytdl-" + safe_label + "." + random_hex(8));
        if (std::filesystem::create_directory(candidate, ec) && !ec) {
            return ScopedOutputTempDir(std::move(candidate));
        }
    }

    if (error_out) *error_out = "Unable to create unique temporary directory in output folder.";
    return std::nullopt;
}

} // namespace ytdl::core
