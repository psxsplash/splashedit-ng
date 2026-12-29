#include "emulator.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

static constexpr size_t kMaxLines = 400;
// A shell's line is broken here: `cat` of a file with no line ends stays drawable.
static constexpr size_t kMaxShellLine = 4096;
// What one drain() takes at most, more than a pipe holds: a command that
// prints without a pause (`yes`) must not keep the caller, a frame, in it.
static constexpr size_t kMaxDrain = 256 * 1024;
// How long stop() lets the process close itself before it is killed.
static constexpr Uint64 kStopGraceMs = 1000;

Emulator::~Emulator() { stop(); }

#ifdef _WIN32
// One job for every player, never closed: when this process ends, however it
// ends, the system closes the handle and kills what is in the job. Not
// inheritable, so a player holds no handle that would keep the job open.
static HANDLE killOnCloseJob() {
    HANDLE j = CreateJobObjectW(nullptr, nullptr);
    if (!j) return nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(j, JobObjectExtendedLimitInformation, &li, sizeof li)) {
        CloseHandle(j);
        return nullptr;
    }
    return j;
}
static HANDLE playerJob() {
    static HANDLE job = killOnCloseJob();
    return job;
}

// Into the job straight after it starts (SDL cannot start it suspended);
// what it starts later is in the job too. Best effort: if it fails the
// player runs as before, stopped with the editor but not on a crash.
static void joinJob(HANDLE job, int64_t pid) {
    if (!job || pid <= 0) return;
    HANDLE proc = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(pid));
    if (!proc) return;
    AssignProcessToJobObject(job, proc);
    CloseHandle(proc);
}
#endif

#ifdef __linux__
// The trampoline's first argument: argv is <self> kTrampoline <editor pid> <program> <args...>.
static const char kTrampoline[] = "--splashedit-player-of";

// Whether execvp would find `prog`: only then is it started through the
// trampoline, so a missing program still fails start() as it did before.
static bool runnable(const std::string& prog) {
    if (prog.empty()) return false;
    if (prog.find('/') != std::string::npos) return access(prog.c_str(), X_OK) == 0;
    const char* path = std::getenv("PATH");
    std::string dirs = path ? path : "/usr/bin:/bin";
    for (size_t at = 0; at <= dirs.size();) {
        size_t end = dirs.find(':', at);
        if (end == std::string::npos) end = dirs.size();
        std::string dir = dirs.substr(at, end - at);
        if (dir.empty()) dir = ".";
        if (access((dir + "/" + prog).c_str(), X_OK) == 0) return true;
        at = end + 1;
    }
    return false;
}
#endif

#ifndef _WIN32
// As kTrampoline, for a shell: it leads a process group of its own, so that
// stop() reaches the commands it is running.
static const char kShellTrampoline[] = "--splashedit-shell-of";

static std::string selfPath() {
#ifdef __APPLE__
    char buf[4096];
    uint32_t n = sizeof buf;
    return _NSGetExecutablePath(buf, &n) == 0 ? buf : std::string();
#else
    return "/proc/self/exe";
#endif
}
#endif

bool Emulator::childTrampoline(int argc, char** argv, int* exitCode) {
#ifndef _WIN32
    if (argc >= 4 && std::strcmp(argv[1], kShellTrampoline) == 0) {
        setpgid(0, 0);
        // SDL ignores it in the editor, and a shell cannot undo that:
        // `yes | head -1` would complain, or never end.
        signal(SIGPIPE, SIG_DFL);
#ifdef __linux__
        prctl(PR_SET_PDEATHSIG, SIGHUP);
#endif
        execvp(argv[3], argv + 3);
        std::fprintf(stderr, "Cannot start %s: %s\n", argv[3], std::strerror(errno));
        *exitCode = 127;
        return true;
    }
#endif
#ifdef __linux__
    if (argc < 4 || std::strcmp(argv[1], kTrampoline) != 0) return false;
    // Killed when the thread that started it ends: start() runs on the
    // editor's main thread, which ends with the editor. Survives the exec.
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    // The editor may have died before the prctl: then this was reparented.
    if (long(getppid()) != std::atol(argv[2])) {
        *exitCode = 1;
        return true;
    }
    execvp(argv[3], argv + 3);
    std::fprintf(stderr, "Cannot start %s: %s\n", argv[3], std::strerror(errno));
    *exitCode = 127;
    return true;
#else
    (void)argc;
    (void)argv;
    (void)exitCode;
    return false;
#endif
}

bool Emulator::start(const std::vector<std::string>& cmd, std::string* error) {
    return launch(cmd, nullptr, false, error);
}

bool Emulator::startShell(const std::string& dir, std::string* error) {
#ifdef _WIN32
    // UTF-8 output, and a prompt that is only a space: the editor shows the commands typed.
    const std::vector<std::string> cmd = {"cmd.exe", "/D", "/Q", "/K", "chcp 65001>nul & prompt $S"};
#else
    const std::vector<std::string> cmd = {"/bin/sh"};
#endif
    return launch(cmd, dir.empty() ? nullptr : dir.c_str(), true, error);
}

bool Emulator::write(const std::string& text) {
    SDL_IOStream* in = m_proc && m_shell ? SDL_GetProcessInput(m_proc) : nullptr;
    if (!in) return false;
    // cmd.exe's prompt, a space, does not belong before what the command prints.
    if (m_partial.find_first_not_of(' ') == std::string::npos) m_partial.clear();
    // Not flushed: SDL holds nothing back, and on Windows a flush waits until
    // the shell has read it, which it does not do while a command runs.
    return SDL_WriteIO(in, text.data(), text.size()) == text.size();
}

bool Emulator::launch(const std::vector<std::string>& cmd, const char* dir, bool shell, std::string* error) {
    stop();
    m_shell = shell;
    m_exit.reset();
    m_lines.clear();
    m_partial.clear();
    m_restart = false;
    m_total = 0;
    std::vector<std::string> run = cmd;
#ifdef __linux__
    // Through this program again (the child's /proc/self/exe is this
    // program's image until it execs, even if the file was replaced since),
    // which sets the parent-death signal and becomes `cmd`, keeping its pid.
    if (!shell && !cmd.empty() && runnable(cmd[0]))
        run.insert(run.begin(), {"/proc/self/exe", kTrampoline, std::to_string(getpid())});
#endif
#ifndef _WIN32
    if (shell && !selfPath().empty()) run.insert(run.begin(), {selfPath(), kShellTrampoline, std::to_string(getpid())});
#endif
    std::vector<const char*> args;
    for (const std::string& a : run) args.push_back(a.c_str());
    args.push_back(nullptr);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,
                          shell ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_NULL);
    if (dir) SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, dir);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
#ifdef _WIN32
    // Without a console window of its own. SDL then does not tell the exit code: see endCode().
    if (shell) SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#endif
    m_proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!m_proc) {
        if (error) *error = SDL_GetError();
        return false;
    }
#ifdef _WIN32
    if (shell) {
        m_job = killOnCloseJob();
        m_handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid()));
    }
    joinJob(shell ? m_job : playerJob(), pid());
#endif
    return true;
}

int64_t Emulator::pid() const {
    if (!m_proc) return 0;
    return SDL_GetNumberProperty(SDL_GetProcessProperties(m_proc), SDL_PROP_PROCESS_PID_NUMBER, 0);
}

void Emulator::addText(const char* data, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        char c = data[i];
        if (c == '\r') {
            m_restart = true;
            continue;
        }
        if (c != '\n') {
            // A shell command that returns to the line's start prints over it (a progress line).
            if (m_shell && m_restart) m_partial.clear();
            m_restart = false;
            if (m_shell && m_partial.size() >= kMaxShellLine && (static_cast<unsigned char>(c) & 0xC0) != 0x80)
                endLine();
            m_partial += c;
            continue;
        }
        m_restart = false;
        endLine();
    }
}

void Emulator::endLine() {
    m_lines.push_back(std::move(m_partial));
    m_partial.clear();
    ++m_total;
    if (m_lines.size() > kMaxLines) m_lines.pop_front();
}

void Emulator::note(const std::string& line) {
    m_lines.push_back(line);
    ++m_total;
    if (m_lines.size() > kMaxLines) m_lines.pop_front();
}

void Emulator::drain() {
    SDL_IOStream* out = SDL_GetProcessOutput(m_proc);
    if (!out) return;
    char buf[4096];
    for (size_t got = 0; got < kMaxDrain;) {
        size_t n = SDL_ReadIO(out, buf, sizeof buf);
        if (n == 0) break;
        addText(buf, n);
        got += n;
    }
}

// The exit code once SDL has seen the process end.
int Emulator::endCode(int code) {
#ifdef _WIN32
    if (m_handle) {
        DWORD real = 0;
        if (GetExitCodeProcess(m_handle, &real)) code = int(real);
        CloseHandle(m_handle);
        m_handle = nullptr;
    }
#endif
    return code;
}

void Emulator::poll() {
    if (!m_proc) return;
    drain();
    int code = 0;
    if (!SDL_WaitProcess(m_proc, false, &code)) return;
    drain();
    if (!m_partial.empty()) endLine();
    if (m_shell) hangUp();
    SDL_DestroyProcess(m_proc);
    m_proc = nullptr;
    m_exit = endCode(code);
}

// The shell has ended by itself: what it left running in the background goes
// too, as when a terminal window closes.
void Emulator::hangUp() {
#ifdef _WIN32
    if (m_job) CloseHandle(m_job);
    m_job = nullptr;
#else
    if (pid() > 0) kill(-pid_t(pid()), SIGHUP);
#endif
}

// Ends the process, a shell with everything it started.
void Emulator::killTree(bool force) {
#ifdef _WIN32
    if (m_job) {
        CloseHandle(m_job);
        m_job = nullptr;
        return;
    }
#else
    if (m_shell && pid() > 0) {
        // No group: it was stopped before it made one, or all of it has ended.
        if (kill(-pid_t(pid()), force ? SIGKILL : SIGTERM) == 0 || errno != ESRCH) return;
    }
#endif
    SDL_KillProcess(m_proc, force);
}

void Emulator::stop() {
    if (!m_proc) return;
    // Ask first, then force. On Windows the polite kill posts WM_CLOSE, which
    // pcsx-redux run without its UI never reads, so waiting on it alone hangs.
    int code = 0;
    bool ended = false;
    killTree(false);
    for (Uint64 start = SDL_GetTicks(); !ended && SDL_GetTicks() - start < kStopGraceMs; SDL_Delay(10))
        ended = SDL_WaitProcess(m_proc, false, &code);
    if (!ended) {
        killTree(true);
        SDL_WaitProcess(m_proc, true, &code);
    } else if (m_shell) {
        killTree(true);  // the shell went, a command that ignores being asked may not have
    }
    drain();
    SDL_DestroyProcess(m_proc);
    m_proc = nullptr;
    m_exit = endCode(code);
}
