# YTDL-Hub

Downloader de mídia desktop portátil com interface moderna em **BamboUI**, fila em lote, seleção inteligente de vídeo/áudio e validação automática de integridade.

Construído para rodar **sem instalação** no **Windows (`.exe` portátil)** e no **Linux (`AppImage`)**.

## Recursos

- **Fila em lote inteligente:** cole múltiplas URLs ou importe um arquivo `.txt` (com deduplicação automática de playlists).
- **Modos de download:**
  - Melhor qualidade disponível (preferência **VP9**)
  - Melhor qualidade até **1080p** (preferência **H.264**)
  - Somente áudio (**MP3** com capa embutida)
  - Somente **thumbnails** em máxima resolução (`maxresdefault`) para canais e playlists do YouTube
- **Idioma sincronizado:** detecta o idioma do sistema operacional por padrão e usa a mesma preferência para selecionar faixas de áudio dubladas (com opção de usar o áudio original sem perguntar).
- **Publicação atômica e validação:** valida streams via `ffprobe`, grava metadados de origem (`source_id`, `source_url`, `source_extractor`), evita sobrescrever arquivos de origens diferentes e limpa temporários automaticamente em caso de cancelamento.
- **Portátil de verdade:** localiza `yt-dlp`, `ffmpeg`, `ffprobe` e `deno` embutidos/locais e permite atualizar o `yt-dlp` direto pela interface.

## Download

Baixe a versão mais recente na aba [Releases](../../releases):

- **Windows (x64):** `YTDL-Hub-windows-x64-portable.zip` (ou `YTDL-Hub.exe` portátil — não requer instalação)
- **Linux (x86_64):** `YTDL-Hub-x86_64.AppImage` (`chmod +x YTDL-Hub-x86_64.AppImage && ./YTDL-Hub-x86_64.AppImage`)

## Estrutura do Projeto

- `src/core/` — Motor de parsing, análise de formatos, download, merge e validação.
- `src/ui/` — Interface construída com BamboUI.
- `locales/` — Arquivos JSON de tradução e prioridade de idioma de áudio.
- `packaging/` — Scripts e metadados de empacotamento para AppImage e Windows portátil.

## Licença

MIT
