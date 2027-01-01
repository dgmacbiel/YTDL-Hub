#pragma once

#include <filesystem>
#include <string>

namespace ytdl::core {

enum class BinaryOrigin {
    NotFound,
    BundledLocal,  // ./bin ou mesmo diretório do executável / AppDir
    UserCache,     // pasta de cache/update portátil do YTDL-Hub
    SystemPath     // encontrado no PATH do SO
};

struct BinaryInfo {
    std::string name;
    bool available = false;
    bool functional = false;
    std::filesystem::path path;
    std::string version;
    BinaryOrigin origin = BinaryOrigin::NotFound;
};

struct DependencyReport {
    BinaryInfo ytdlp;
    BinaryInfo ffmpeg;
    BinaryInfo ffprobe;
    BinaryInfo deno;

    // Obrigatórios para o funcionamento básico do motor.
    bool core_ready() const noexcept {
        return ytdlp.functional && ffmpeg.functional && ffprobe.functional;
    }
};

class BinaryLocator {
public:
    // Diretório onde atualizações do yt-dlp podem ser salvas sem recompilar.
    static std::filesystem::path portable_cache_bin_dir();

    // Localiza um binário específico na ordem: local/bundled -> cache -> PATH.
    static BinaryInfo find_binary(const std::string& base_name);

    // Localiza e testa yt-dlp, ffmpeg, ffprobe e deno.
    static DependencyReport inspect_all();
};

} // namespace ytdl::core
