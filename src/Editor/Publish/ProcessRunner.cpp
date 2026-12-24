#include "ProcessRunner.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <span>
#include <string>

#include "../Project/DecimalParse.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace publish
{
    namespace
    {
        std::string ToUtf8(const std::wstring &wide)
        {
#ifdef _WIN32
            if(wide.empty())
            {
                return {};
            }
            const int needed =
                WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                    nullptr, 0, nullptr, nullptr);
            std::string out(static_cast<std::size_t>(needed), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                out.data(), needed, nullptr, nullptr);
            return out;
#else
            (void)wide;
            return {};
#endif
        }

        std::wstring ToWide(std::string_view utf8)
        {
#ifdef _WIN32
            if(utf8.empty())
            {
                return {};
            }
            const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                                                   static_cast<int>(utf8.size()), nullptr, 0);
            std::wstring out(static_cast<std::size_t>(needed), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                out.data(), needed);
            return out;
#else
            (void)utf8;
            return {};
#endif
        }

        void AppendCapped(std::string &output, bool &truncated, std::size_t cap,
                          std::string_view chunk)
        {
            if(cap == 0)
            {
                return;
            }
            if(output.size() + chunk.size() <= cap)
            {
                output.append(chunk);
                return;
            }
            truncated = true;
            const std::size_t keepTail = cap;
            std::string merged;
            merged.reserve(keepTail);
            const std::string incoming(output);
            const std::string extra(chunk);
            const std::string all = incoming + extra;
            merged.assign(all.substr(all.size() - keepTail));
            output = std::move(merged);
        }

        void EmitLines(std::string &pending, std::string_view chunk,
                       const std::function<void(std::string_view)> &onLine,
                       std::string &output, bool &truncated, std::size_t cap)
        {
            AppendCapped(output, truncated, cap, chunk);
            pending.append(chunk);
            std::size_t pos = 0;
            while(true)
            {
                const auto nl = pending.find('\n', pos);
                if(nl == std::string::npos)
                {
                    break;
                }
                std::string_view line(pending.data() + pos, nl - pos + 1);
                if(onLine)
                {
                    onLine(line);
                }
                pos = nl + 1;
            }
            if(pos > 0)
            {
                pending.erase(0, pos);
            }
        }
    } // namespace

    ProcessResult IProcessRunner::Run(const ProcessOptions &options,
                                      const std::function<void(std::string_view)> &onLine)
    {
        if(options.stop.stop_requested()) return {};
        const auto begin = std::chrono::steady_clock::now();
        ProcessResult result;
        result.started = true;
        const int code = Run(options.command, [&](std::string_view line) {
            AppendCapped(result.output, result.truncated, options.maxOutputBytes, line);
            if(onLine)
            {
                onLine(line);
            }
        });
        // Run(string) already streams whole chunks; output collected above.
        result.exitCode = code;
        result.started  = code != -1;
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - begin;
        result.seconds                              = elapsed.count();
        return result;
    }

    bool IProcessRunner::LaunchDetached(const std::string &,
                                        const std::filesystem::path &, bool)
    {
        return false;
    }

#ifdef _WIN32
    namespace
    {
        struct CloseWinHandle
        {
            void operator()(HANDLE handle) const
            {
                CloseHandle(handle);
            }
        };
        using WinHandle = std::unique_ptr<void, CloseWinHandle>;

        class ChildHandles
        {
          public:
            ChildHandles()                                = default;
            ChildHandles(const ChildHandles &)            = delete;
            ChildHandles &operator=(const ChildHandles &) = delete;

            ~ChildHandles()
            {
                if(mList) DeleteProcThreadAttributeList(mList);
            }

            LPPROC_THREAD_ATTRIBUTE_LIST Set(std::span<HANDLE> handles)
            {
                SIZE_T bytes = 0;
                InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
                if(bytes == 0) return nullptr;
                mStorage.resize(bytes);
                auto *list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(mStorage.data());
                if(!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) return nullptr;
                mList = list;
                return UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                 handles.data(), handles.size_bytes(), nullptr,
                                                 nullptr)
                           ? mList
                           : nullptr;
            }

          private:
            std::vector<std::byte> mStorage;
            LPPROC_THREAD_ATTRIBUTE_LIST mList = nullptr;
        };

        std::wstring ComSpec()
        {
            wchar_t buffer[MAX_PATH];
            const DWORD len = GetEnvironmentVariableW(L"COMSPEC", buffer, MAX_PATH);
            if(len > 0 && len < MAX_PATH)
            {
                return buffer;
            }
            return L"cmd.exe";
        }

        std::wstring ShellCommandLine(const std::string &command)
        {
            // cmd.exe /S /C "<command>" preserves _popen semantics without a window.
            return ComSpec() + L" /S /C \"" + ToWide(command) + L"\"";
        }
    } // namespace

    int SystemProcessRunner::Run(const std::string &command,
                                 const std::function<void(std::string_view)> &onLine)
    {
        ProcessOptions options;
        options.command = command;
        return Run(options, onLine).exitCode;
    }

    ProcessResult SystemProcessRunner::Run(
        const ProcessOptions &options, const std::function<void(std::string_view)> &onLine)
    {
        const auto begin = std::chrono::steady_clock::now();
        ProcessResult result;
        if(options.stop.stop_requested()) return result;

        WinHandle job;
        if(options.stop.stop_possible())
        {
            job.reset(CreateJobObjectW(nullptr, nullptr));
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                                &limits, sizeof(limits)))
            {
                return result;
            }
        }

        SECURITY_ATTRIBUTES sa {};
        sa.nLength              = sizeof(sa);
        sa.bInheritHandle       = TRUE;
        sa.lpSecurityDescriptor = nullptr;

        HANDLE readPipe  = nullptr;
        HANDLE writePipe = nullptr;
        if(!CreatePipe(&readPipe, &writePipe, &sa, 0) || !readPipe || !writePipe)
        {
            if(readPipe)
            {
                CloseHandle(readPipe);
            }
            if(writePipe)
            {
                CloseHandle(writePipe);
            }
            result.exitCode = -1;
            result.started  = false;
            return result;
        }
        WinHandle readEnd(readPipe);
        WinHandle writeEnd(writePipe);
        if(!SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0)) return result;

        const auto openNull = [&](DWORD access) {
            const auto handle = CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            return WinHandle(handle == INVALID_HANDLE_VALUE ? nullptr : handle);
        };
        auto input = openNull(GENERIC_READ);
        if(!input) return result;
        WinHandle errorOutput;
        if(!options.mergeStderr)
        {
            HANDLE inheritedError   = nullptr;
            const auto parent       = GetCurrentProcess();
            const auto stderrHandle = GetStdHandle(STD_ERROR_HANDLE);
            if(stderrHandle && stderrHandle != INVALID_HANDLE_VALUE &&
               DuplicateHandle(parent, stderrHandle, parent, &inheritedError, 0, TRUE,
                               DUPLICATE_SAME_ACCESS))
                errorOutput.reset(inheritedError);
            else
                errorOutput = openNull(GENERIC_WRITE);
            if(!errorOutput) return result;
        }

        STARTUPINFOEXW si{};
        si.StartupInfo.cb         = sizeof(si);
        si.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdOutput = writePipe;
        si.StartupInfo.hStdError  = options.mergeStderr ? writePipe : errorOutput.get();
        si.StartupInfo.hStdInput  = input.get();
        std::array handles{writePipe, input.get(), errorOutput.get()};
        ChildHandles attributes;
        si.lpAttributeList =
            attributes.Set(std::span(handles).first(options.mergeStderr ? 2u : 3u));
        if(!si.lpAttributeList) return result;

        std::wstring cmdLine = ShellCommandLine(options.command);
        const wchar_t *workDir =
            options.workDir.empty() ? nullptr : options.workDir.c_str();

        PROCESS_INFORMATION pi {};
        DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT;
        if(!options.hideWindow)
        {
            flags &= static_cast<DWORD>(~CREATE_NO_WINDOW);
        }
        if(job) flags |= CREATE_SUSPENDED;
        const BOOL spawned = CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, TRUE, flags,
                                            nullptr, workDir, &si.StartupInfo, &pi);
        writeEnd.reset(); // Only the child keeps a writer open.
        if(!spawned)
        {
            result.exitCode = -1;
            result.started  = false;
            const std::chrono::duration<double> elapsed =
                std::chrono::steady_clock::now() - begin;
            result.seconds = elapsed.count();
            return result;
        }
        WinHandle process(pi.hProcess);
        WinHandle thread(pi.hThread);
        if(job && (!AssignProcessToJobObject(job.get(), process.get()) ||
                   ResumeThread(thread.get()) == static_cast<DWORD>(-1)))
        {
            TerminateProcess(process.get(), 1);
            WaitForSingleObject(process.get(), INFINITE);
            return result;
        }
        result.started = true;

        std::string pending;
        std::array<char, 4096> buffer {};
        while(!options.stop.stop_requested())
        {
            DWORD requested = static_cast<DWORD>(buffer.size());
            if(job)
            {
                DWORD available = 0;
                if(!PeekNamedPipe(readEnd.get(), nullptr, 0, nullptr, &available, nullptr)) break;
                if(available == 0)
                {
                    if(WaitForSingleObject(process.get(), 25) != WAIT_TIMEOUT)
                    {
                        if(!PeekNamedPipe(readEnd.get(), nullptr, 0, nullptr, &available,
                                          nullptr) ||
                           available == 0)
                            break;
                    }
                    else
                    {
                        continue;
                    }
                }
                requested = (std::min)(requested, available);
            }
            DWORD bytesRead = 0;
            if(!ReadFile(readEnd.get(), buffer.data(), requested, &bytesRead, nullptr) ||
               bytesRead == 0)
                break;
            EmitLines(pending, std::string_view(buffer.data(), bytesRead), onLine,
                      result.output, result.truncated, options.maxOutputBytes);
        }
        if(!pending.empty())
        {
            if(onLine)
            {
                onLine(pending);
            }
        }
        readEnd.reset();

        if(job)
        {
            while(!options.stop.stop_requested() &&
                  WaitForSingleObject(process.get(), 25) == WAIT_TIMEOUT)
            {
            }
            if(options.stop.stop_requested())
            {
                job.reset(); // Kills the shell and its descendants.
                WaitForSingleObject(process.get(), INFINITE);
                result.seconds =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
                return result;
            }
        }
        else
        {
            WaitForSingleObject(process.get(), INFINITE);
        }
        DWORD code = 1;
        if(!GetExitCodeProcess(process.get(), &code))
        {
            code = 1;
        }

        result.exitCode = static_cast<int>(code);
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - begin;
        result.seconds                              = elapsed.count();
        return result;
    }

    bool SystemProcessRunner::LaunchDetached(const std::string &command,
                                             const std::filesystem::path &workDir, bool showWindow)
    {
        STARTUPINFOW si {};
        si.cb      = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = showWindow ? SW_SHOWNORMAL : SW_HIDE;

        PROCESS_INFORMATION pi {};
        std::wstring cmdLine = ShellCommandLine(command);
        const wchar_t *dir   = workDir.empty() ? nullptr : workDir.c_str();
        const BOOL spawned =
            CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW | DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT,
                           nullptr, dir, &si, &pi);
        if(!spawned)
        {
            return false;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
#else
    namespace
    {
        bool SpawnPipedShell(std::string &shell, int &reader, pid_t &child)
        {
            int ends[2];
#if defined(__linux__)
            if(pipe2(ends, O_CLOEXEC) != 0) return false;
#else
            if(pipe(ends) != 0) return false;
            fcntl(ends[0], F_SETFD, FD_CLOEXEC);
            fcntl(ends[1], F_SETFD, FD_CLOEXEC);
#endif
            reader           = ends[0];
            const int writer = ends[1];

            posix_spawn_file_actions_t actions;
            posix_spawnattr_t attributes;
            const int actionsError    = posix_spawn_file_actions_init(&actions);
            const int attributesError = posix_spawnattr_init(&attributes);
            bool success              = false;
            if(!actionsError && !attributesError)
            {
                char shellPath[]   = "/bin/sh";
                char shellOption[] = "-c";
                char *argv[]       = {shellPath, shellOption, shell.data(), nullptr};
                success = posix_spawn_file_actions_addclose(&actions, reader) == 0 &&
                          posix_spawn_file_actions_adddup2(&actions, writer, STDOUT_FILENO) == 0 &&
                          posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP) == 0 &&
                          posix_spawnattr_setpgroup(&attributes, 0) == 0 &&
                          posix_spawn(&child, shellPath, &actions, &attributes, argv, environ) == 0;
            }
            if(!actionsError) posix_spawn_file_actions_destroy(&actions);
            if(!attributesError) posix_spawnattr_destroy(&attributes);
            close(writer);
            if(!success) close(reader);
            return success;
        }

        void StopChild(pid_t child)
        {
            kill(-child, SIGKILL);
            while(waitpid(child, nullptr, 0) < 0 && errno == EINTR)
            {
            }
        }
    } // namespace

    int SystemProcessRunner::Run(const std::string &command,
                                 const std::function<void(std::string_view)> &onLine)
    {
        ProcessOptions options;
        options.command = command;
        return Run(options, onLine).exitCode;
    }

    ProcessResult SystemProcessRunner::Run(
        const ProcessOptions &options, const std::function<void(std::string_view)> &onLine)
    {
        const auto begin = std::chrono::steady_clock::now();
        ProcessResult result;

        std::string shell = options.command;
        if(!options.workDir.empty())
        {
            shell = "cd \"" + options.workDir.string() + "\" && (" + shell + ")";
        }
        if(options.mergeStderr)
        {
            shell += " 2>&1";
        }
        int reader  = -1;
        pid_t child = -1;
        if(options.stop.stop_requested() || !SpawnPipedShell(shell, reader, child)) return result;
        result.started = true;

        std::string pending;
        std::array<char, 4096> buffer {};
        try
        {
            while(!options.stop.stop_requested())
            {
                pollfd ready{reader, POLLIN, 0};
                const int polled = poll(&ready, 1, 25);
                if(polled == 0 || (polled < 0 && errno == EINTR)) continue;
                if(polled < 0) break;
                const auto count = read(reader, buffer.data(), buffer.size());
                if(count < 0 && errno == EINTR) continue;
                if(count <= 0) break;
                EmitLines(pending, std::string_view(buffer.data(), static_cast<std::size_t>(count)),
                          onLine, result.output, result.truncated, options.maxOutputBytes);
            }
            if(!pending.empty() && onLine) onLine(pending);
        }
        catch(...)
        {
            close(reader);
            StopChild(child);
            throw;
        }
        close(reader);

        int status   = 0;
        pid_t waited = 0;
        while(!options.stop.stop_requested())
        {
            waited = waitpid(child, &status, WNOHANG);
            if(waited < 0 && errno == EINTR)
            {
                waited = 0;
                continue;
            }
            if(waited != 0) break;
            poll(nullptr, 0, 25);
        }
        if(waited == 0)
            StopChild(child);
        else if(waited == child && WIFEXITED(status))
            result.exitCode = WEXITSTATUS(status);
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - begin;
        result.seconds                              = elapsed.count();
        (void)ToUtf8(L"");
        (void)ToWide("");
        return result;
    }

    bool SystemProcessRunner::LaunchDetached(const std::string &command,
                                             const std::filesystem::path &workDir, bool)
    {
        std::string shell = command;
        if(!workDir.empty())
        {
            shell = "cd \"" + workDir.string() + "\" && (" + shell + ")";
        }
        shell += " >/dev/null 2>&1 &";
        pid_t pid         = 0;
        char shBin[]      = "/bin/sh";
        char shArg[]      = "sh";
        char dashC[]      = "-c";
        std::string shellMut = shell;
        char *const argv[]   = {shArg, dashC, shellMut.data(), nullptr};
        if(posix_spawn(&pid, shBin, nullptr, nullptr, argv, environ) == 0)
        {
            return true;
        }
        return std::system(shell.c_str()) == 0;
    }
#endif

    bool TryParseNinjaProgress(std::string_view line, float &outProgress)
    {
        const auto open = line.find('[');
        if(open == std::string_view::npos)
        {
            return false;
        }
        const auto slash = line.find('/', open + 1);
        if(slash == std::string_view::npos)
        {
            return false;
        }
        const auto close = line.find(']', slash + 1);
        if(close == std::string_view::npos)
        {
            return false;
        }

        int current = 0;
        int total   = 0;
        if(!fg::parse::ParseDecimalInt(line.substr(open + 1, slash - open - 1), current) ||
           !fg::parse::ParseDecimalInt(line.substr(slash + 1, close - slash - 1), total))
        {
            return false;
        }

        if(total <= 0)
        {
            return false;
        }
        outProgress = static_cast<float>(current) / static_cast<float>(total);
        return true;
    }
} // namespace publish
