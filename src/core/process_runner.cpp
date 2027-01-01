#include "core/process_runner.hpp"

#include <array>
#include <cstring>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <thread>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace ytdl::core {

namespace {

void flush_lines(
    std::string& buffer,
    const std::function<void(const std::string&)>& callback,
    bool flush_remainder
) {
    if (!callback) {
        return;
    }
    std::size_t start = 0;
    while (true) {
        std::size_t pos = buffer.find_first_of("\r\n", start);
        if (pos == std::string::npos) {
            break;
        }
        std::string line = buffer.substr(start, pos - start);
        if (!line.empty()) {
            callback(line);
        }
        start = pos + 1;
        if (start < buffer.size() && buffer[pos] == '\r' && buffer[start] == '\n') {
            ++start;
        }
    }
    if (start > 0) {
        buffer.erase(0, start);
    }
    if (flush_remainder && !buffer.empty()) {
        callback(buffer);
        buffer.clear();
    }
}

#ifdef _WIN32

std::wstring utf8_to_wide(const std::string& input) {
    if (input.empty()) {
        return {};
    }
    int size = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    std::wstring output(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), output.data(), size);
    return output;
}

std::wstring quote_windows_arg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out = L"\"";
    for (auto it = arg.begin(); ; ++it) {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        } else if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

#endif

} // namespace

ProcessResult run_process(
    const std::filesystem::path& executable,
    const std::vector<std::string>& args,
    const ProcessOptions& options
) {
    ProcessResult result;

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = TRUE;

    HANDLE out_read = nullptr, out_write = nullptr;
    HANDLE err_read = nullptr, err_write = nullptr;

    if (!CreatePipe(&out_read, &out_write, &sa, 0) ||
        !SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0) ||
        !CreatePipe(&err_read, &err_write, &sa, 0) ||
        !SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0)) {
        result.launch_failed = true;
        result.launch_error = "Failed to create Windows pipes.";
        if (out_read) CloseHandle(out_read);
        if (out_write) CloseHandle(out_write);
        if (err_read) CloseHandle(err_read);
        if (err_write) CloseHandle(err_write);
        return result;
    }

    std::wstring cmdline = quote_windows_arg(executable.wstring());
    for (const auto& arg : args) {
        cmdline.push_back(L' ');
        cmdline += quote_windows_arg(utf8_to_wide(arg));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(STARTUPINFOW);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out_write;
    si.hStdError = err_write;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring workdir = options.working_dir.empty() ? L"" : options.working_dir.wstring();
    BOOL ok = CreateProcessW(
        nullptr,
        cmdline.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workdir.empty() ? nullptr : workdir.c_str(),
        &si,
        &pi
    );

    CloseHandle(out_write);
    CloseHandle(err_write);

    if (!ok) {
        CloseHandle(out_read);
        CloseHandle(err_read);
        result.launch_failed = true;
        result.launch_error = "CreateProcessW failed with code " + std::to_string(GetLastError());
        return result;
    }

    auto read_pipe = [](HANDLE handle, bool capture, std::string& out_all,
                        const std::function<void(const std::string&)>& cb) {
        std::array<char, 4096> buf{};
        std::string line_buf;
        DWORD bytes = 0;
        while (ReadFile(handle, buf.data(), static_cast<DWORD>(buf.size()), &bytes, nullptr) && bytes > 0) {
            if (capture) {
                out_all.append(buf.data(), bytes);
            }
            if (cb) {
                line_buf.append(buf.data(), bytes);
                flush_lines(line_buf, cb, false);
            }
        }
        flush_lines(line_buf, cb, true);
    };

    std::thread t_out(read_pipe, out_read, options.capture_stdout, std::ref(result.stdout_text), options.on_stdout_line);
    std::thread t_err(read_pipe, err_read, options.capture_stderr, std::ref(result.stderr_text), options.on_stderr_line);

    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT) {
        if (options.cancel_flag && options.cancel_flag->load()) {
            result.cancelled = true;
            TerminateProcess(pi.hProcess, 130);
            break;
        }
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    result.exit_code = static_cast<int>(exit_code);

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    t_out.join();
    t_err.join();
    CloseHandle(out_read);
    CloseHandle(err_read);
    return result;

#else
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
        result.launch_failed = true;
        result.launch_error = std::strerror(errno);
        if (out_pipe[0] != -1) { close(out_pipe[0]); close(out_pipe[1]); }
        if (err_pipe[0] != -1) { close(err_pipe[0]); close(err_pipe[1]); }
        return result;
    }

    pid_t pid = fork();
    if (pid < 0) {
        result.launch_failed = true;
        result.launch_error = std::strerror(errno);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);
        return result;
    }

    if (pid == 0) {
        // Processo filho
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(err_pipe[1], STDERR_FILENO);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);

        if (!options.working_dir.empty()) {
            if (chdir(options.working_dir.c_str()) != 0) {
                _exit(126);
            }
        }

        std::string exe_str = executable.string();
        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(exe_str.data());
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);

        execvp(exe_str.c_str(), argv.data());
        _exit(127);
    }

    // Processo pai
    close(out_pipe[1]);
    close(err_pipe[1]);

    fcntl(out_pipe[0], F_SETFL, O_NONBLOCK);
    fcntl(err_pipe[0], F_SETFL, O_NONBLOCK);

    bool out_open = true;
    bool err_open = true;
    bool term_sent = false;
    std::string out_line_buf;
    std::string err_line_buf;
    std::array<char, 4096> buf{};

    while (out_open || err_open) {
        if (options.cancel_flag && options.cancel_flag->load() && !term_sent) {
            result.cancelled = true;
            term_sent = true;
            kill(pid, SIGTERM);
        }

        struct pollfd fds[2];
        nfds_t nfds = 0;
        int out_idx = -1;
        int err_idx = -1;
        if (out_open) {
            out_idx = static_cast<int>(nfds);
            fds[nfds++] = {out_pipe[0], POLLIN, 0};
        }
        if (err_open) {
            err_idx = static_cast<int>(nfds);
            fds[nfds++] = {err_pipe[0], POLLIN, 0};
        }

        int rc = poll(fds, nfds, 50);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (rc == 0) {
            continue;
        }

        if (out_idx >= 0 && (fds[out_idx].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = read(out_pipe[0], buf.data(), buf.size());
            if (n > 0) {
                if (options.capture_stdout) {
                    result.stdout_text.append(buf.data(), static_cast<std::size_t>(n));
                }
                if (options.on_stdout_line) {
                    out_line_buf.append(buf.data(), static_cast<std::size_t>(n));
                    flush_lines(out_line_buf, options.on_stdout_line, false);
                }
            } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
                out_open = false;
            }
        }

        if (err_idx >= 0 && (fds[err_idx].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = read(err_pipe[0], buf.data(), buf.size());
            if (n > 0) {
                if (options.capture_stderr) {
                    result.stderr_text.append(buf.data(), static_cast<std::size_t>(n));
                }
                if (options.on_stderr_line) {
                    err_line_buf.append(buf.data(), static_cast<std::size_t>(n));
                    flush_lines(err_line_buf, options.on_stderr_line, false);
                }
            } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
                err_open = false;
            }
        }
    }

    flush_lines(out_line_buf, options.on_stdout_line, true);
    flush_lines(err_line_buf, options.on_stderr_line, true);

    close(out_pipe[0]);
    close(err_pipe[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}

    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
        if (result.exit_code == 127) {
            result.launch_failed = true;
            result.launch_error = "Executable not found: " + executable.string();
        }
    } else if (WIFSIGNALED(status)) {
        result.exit_code = 128 + WTERMSIG(status);
    }

    return result;
#endif
}

} // namespace ytdl::core
