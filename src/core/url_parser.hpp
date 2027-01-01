#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ytdl::core {

struct ParsedUrlsResult {
    std::vector<std::string> urls;
    std::vector<std::string> warnings;
};

// Interpreta texto com uma ou mais URLs (separadas por vírgula, espaço ou
// quebra de linha) ou caminhos para arquivos .txt (ignorando linhas vazias e #).
ParsedUrlsResult parse_input_urls(const std::vector<std::string>& raw_inputs);

// Retorna true para URLs diretas de vídeo do YouTube (watch?v=, youtu.be/, shorts/, live/, embed/)
// que não são playlists nem contêm parâmetro list=.
bool is_probable_direct_youtube_url(std::string_view url);

// Retorna true quando a URL aponta para um vídeo dentro de uma playlist (watch?v=...&list=...).
bool is_video_in_playlist_url(std::string_view url);

// Remove os parâmetros list, index e start_radio da query string da URL.
std::string strip_playlist_params_from_url(std::string_view url);

// Extrai o valor do parâmetro "list" da query string, se existir.
std::optional<std::string> extract_playlist_id_from_url(std::string_view url);

// Verifica se o extractor ou a URL pertencem ao YouTube.
bool is_youtube_item(std::string_view extractor, std::string_view url);

} // namespace ytdl::core
