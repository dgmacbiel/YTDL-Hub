#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace ytdl::core {

// Sanitiza um componente de nome de arquivo/pasta removendo caracteres
// inválidos em Linux/Windows (/:*?"<>|\ e controles) e truncando por bytes UTF-8.
std::string sanitize_path_component(
    std::string_view value,
    std::string_view fallback = "item",
    std::size_t max_bytes = 180
);

// Gera o token de colisão: usa o item_id sanitizado se estável, ou os 12
// primeiros caracteres hexadecimais do SHA-256 da URL.
std::string build_collision_token(
    std::string_view item_id,
    std::string_view item_url
);

// Insere " [<token>]" (e " (<seq>)" se seq > 1) antes da extensão, respeitando
// o limite de 240 bytes UTF-8 no nome do arquivo.
std::filesystem::path destination_with_collision_suffix(
    const std::filesystem::path& destination,
    std::string_view token,
    int sequence = 1
);

// Retorna a pasta padrão de downloads do usuário (~/Downloads ou %USERPROFILE%\Downloads).
std::filesystem::path default_downloads_dir();

// Retorna o caminho completo do executável atual.
std::filesystem::path current_executable_path();

// Diretório temporário RAII criado dentro da pasta de destino (.ytdl-*),
// garantindo mv atômico no mesmo filesystem e limpeza automática em caso de
// erro ou cancelamento.
class ScopedOutputTempDir {
public:
    ScopedOutputTempDir() = default;
    ~ScopedOutputTempDir();

    ScopedOutputTempDir(const ScopedOutputTempDir&) = delete;
    ScopedOutputTempDir& operator=(const ScopedOutputTempDir&) = delete;

    ScopedOutputTempDir(ScopedOutputTempDir&& other) noexcept;
    ScopedOutputTempDir& operator=(ScopedOutputTempDir&& other) noexcept;

    static std::optional<ScopedOutputTempDir> create(
        const std::filesystem::path& base_output_dir,
        std::string_view label,
        std::string* error_out = nullptr
    );

    const std::filesystem::path& path() const noexcept { return path_; }
    bool valid() const noexcept { return !path_.empty(); }
    void cleanup() noexcept;

private:
    explicit ScopedOutputTempDir(std::filesystem::path path);
    std::filesystem::path path_;
};

} // namespace ytdl::core
