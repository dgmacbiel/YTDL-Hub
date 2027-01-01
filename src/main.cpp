#include "core/binary_locator.hpp"
#include "core/fs_utils.hpp"
#include "core/i18n.hpp"
#include "core/url_parser.hpp"

#include <iostream>

namespace {

const char* origin_label(ytdl::core::BinaryOrigin origin) {
    switch (origin) {
        case ytdl::core::BinaryOrigin::BundledLocal: return "local/bundled";
        case ytdl::core::BinaryOrigin::UserCache:    return "cache";
        case ytdl::core::BinaryOrigin::SystemPath:   return "PATH";
        case ytdl::core::BinaryOrigin::NotFound:     return "ausente";
    }
    return "?";
}

void print_binary(const ytdl::core::BinaryInfo& info) {
    std::cout << "  - " << info.name << ": "
              << (info.functional ? "OK" : (info.available ? "ERRO" : "NAO ENCONTRADO"));
    if (!info.version.empty()) {
        std::cout << " (" << info.version << ")";
    }
    if (!info.path.empty()) {
        std::cout << " [" << origin_label(info.origin) << ": " << info.path.string() << "]";
    }
    std::cout << "\n";
}

} // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    ytdl::core::I18n i18n;
    i18n.init();

    std::cout << "=== YTDL-Hub Core Self-Check ===\n";
    std::cout << "Locale sistema: " << ytdl::core::I18n::detect_system_locale() << "\n";
    std::cout << "Locale ativo:   " << i18n.active_meta().code
              << " (" << i18n.active_meta().name << ")\n";
    std::cout << "Audio priority: ";
    for (std::size_t i = 0; i < i18n.active_meta().audio_priority.size(); ++i) {
        if (i > 0) std::cout << ", ";
        std::cout << i18n.active_meta().audio_priority[i];
    }
    std::cout << "\n";
    std::cout << "UI[nav.downloads]: " << i18n.t("nav.downloads") << "\n";
    std::cout << "Downloads dir:  " << ytdl::core::default_downloads_dir().string() << "\n\n";

    auto deps = ytdl::core::BinaryLocator::inspect_all();
    std::cout << "Binarios (" << (deps.core_ready() ? "PRONTO" : "PENDENTE") << "):\n";
    print_binary(deps.ytdlp);
    print_binary(deps.ffmpeg);
    print_binary(deps.ffprobe);
    print_binary(deps.deno);

    return deps.core_ready() ? 0 : 1;
}
