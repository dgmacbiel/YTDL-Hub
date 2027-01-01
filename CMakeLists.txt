cmake_minimum_required(VERSION 3.24)
project(YTDL-Hub VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# JSON para locales/*.json, yt-dlp -J e ffprobe
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# ── BamboUI SDK (pré-compilado oficial) ─────────────────────────────────────
if(WIN32)
    set(BAMBOUI_DEFAULT_ROOT "${CMAKE_SOURCE_DIR}/third_party/bamboui-windows/bambooui-windows-x64")
else()
    set(BAMBOUI_DEFAULT_ROOT "${CMAKE_SOURCE_DIR}/third_party/bamboui-linux/bambooui-linux-x64")
endif()

set(BAMBOUI_ROOT "${BAMBOUI_DEFAULT_ROOT}" CACHE PATH "Caminho raiz do SDK BamboUI (contendo include/ e lib/)")

if(NOT EXISTS "${BAMBOUI_ROOT}/include/bamboo/bamboo.hpp")
    message(FATAL_ERROR
        "SDK do BamboUI não encontrado em '${BAMBOUI_ROOT}'.\n"
        "Baixe a release v0.0.2 de https://github.com/Scrakk-Team/bamboui/releases "
        "e extraia em third_party/bamboui-linux ou informe -DBAMBOUI_ROOT=...")
endif()

add_library(bamboui SHARED IMPORTED)
set_target_properties(bamboui PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${BAMBOUI_ROOT}/include"
)

if(WIN32)
    set_target_properties(bamboui PROPERTIES
        IMPORTED_IMPLIB "${BAMBOUI_ROOT}/lib/bamboo.lib"
        IMPORTED_LOCATION "${BAMBOUI_ROOT}/bin/bamboo.dll"
    )
else()
    set_target_properties(bamboui PROPERTIES
        IMPORTED_LOCATION "${BAMBOUI_ROOT}/lib/libbamboo.so"
    )
endif()

set(CORE_SOURCES
    src/core/binary_locator.cpp
    src/core/download_worker.cpp
    src/core/fs_utils.cpp
    src/core/i18n.cpp
    src/core/media_validator.cpp
    src/core/probe_engine.cpp
    src/core/process_runner.cpp
    src/core/url_parser.cpp
)

set(UI_SOURCES
    src/ui/app_state.cpp
    src/ui/layout_sidebar.cpp
    src/ui/modals.cpp
    src/ui/view_downloads.cpp
    src/ui/view_history.cpp
    src/ui/view_logs.cpp
    src/ui/view_settings.cpp
)

if(WIN32)
    add_executable(YTDL-Hub WIN32 src/main.cpp ${CORE_SOURCES} ${UI_SOURCES} packaging/windows/app.rc)
    target_compile_definitions(YTDL-Hub PRIVATE NOMINMAX)
    if(MSVC)
        # BamboUI (bamboo.dll) usa CRT dinâmico (/MD); /ENTRY:mainCRTStartup permite usar int main() com WIN32
        target_compile_options(YTDL-Hub PRIVATE /utf-8)
        target_link_options(YTDL-Hub PRIVATE /ENTRY:mainCRTStartup)
    elseif(MINGW)
        target_link_options(YTDL-Hub PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    target_link_libraries(YTDL-Hub PRIVATE shell32)
    # Copia bamboo.dll para o diretório do executável após o build
    add_custom_command(TARGET YTDL-Hub POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${BAMBOUI_ROOT}/bin/bamboo.dll"
            "$<TARGET_FILE_DIR:YTDL-Hub>/bamboo.dll"
    )
else()
    add_executable(YTDL-Hub src/main.cpp ${CORE_SOURCES} ${UI_SOURCES})
    set_target_properties(YTDL-Hub PROPERTIES
        OUTPUT_NAME "ytdl-hub"
        BUILD_RPATH "${BAMBOUI_ROOT}/lib;$ORIGIN;$ORIGIN/../lib"
        INSTALL_RPATH "$ORIGIN;$ORIGIN/../lib"
    )
endif()

target_include_directories(YTDL-Hub PRIVATE src)
target_link_libraries(YTDL-Hub PRIVATE nlohmann_json::nlohmann_json bamboui)
