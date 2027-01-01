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

# TODO: adicionar o BamboUI aqui (FetchContent ou add_subdirectory(third_party/bamboui))

set(CORE_SOURCES
    # src/core/binary_locator.cpp
    # src/core/download_worker.cpp
    # src/core/fs_utils.cpp
    # src/core/i18n.cpp
    # src/core/media_validator.cpp
    # src/core/probe_engine.cpp
    # src/core/process_runner.cpp
    # src/core/url_parser.cpp
)

set(UI_SOURCES
    # src/ui/layout_sidebar.cpp
    # src/ui/modals.cpp
    # src/ui/view_downloads.cpp
    # src/ui/view_history.cpp
    # src/ui/view_settings.cpp
)

if(WIN32)
    # WIN32 evita abrir janela de console ao iniciar a GUI no Windows
    add_executable(YTDL-Hub WIN32 src/main.cpp ${CORE_SOURCES} ${UI_SOURCES} packaging/windows/app.rc)
    # Link estático do runtime (portátil sem pedir DLLs do MSVC/MinGW)
    if(MSVC)
        set_property(TARGET YTDL-Hub PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    elseif(MINGW)
        target_link_options(YTDL-Hub PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
else()
    add_executable(YTDL-Hub src/main.cpp ${CORE_SOURCES} ${UI_SOURCES})
    set_target_properties(YTDL-Hub PROPERTIES OUTPUT_NAME "ytdl-hub")
endif()

target_include_directories(YTDL-Hub PRIVATE src)
target_link_libraries(YTDL-Hub PRIVATE nlohmann_json::nlohmann_json)
