#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ytdl::core {

struct ProcessResult {
    int exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
    bool cancelled = false;
    bool launch_failed = false;
    std::string launch_error;
};

struct ProcessOptions {
    std::filesystem::path working_dir;
    bool capture_stdout = true;
    bool capture_stderr = true;
    std::function<void(const std::string&)> on_stdout_line;
    std::function<void(const std::string&)> on_stderr_line;
    std::atomic<bool>* cancel_flag = nullptr;
};

// Executa um processo externo sem invocar shell, com suporte a captura de
// saída linha-a-linha e cancelamento cooperativo. No Windows usa CREATE_NO_WINDOW.
ProcessResult run_process(
    const std::filesystem::path& executable,
    const std::vector<std::string>& args,
    const ProcessOptions& options = {}
);

} // namespace ytdl::core
