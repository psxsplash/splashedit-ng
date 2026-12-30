// A process the editor starts: the pcsx-redux of Play, or a console's command
// shell. Output captured line by line, stopped with the editor.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

struct SDL_Process;

class Emulator {
  public:
    Emulator() = default;
    Emulator(const Emulator&) = delete;
    Emulator& operator=(const Emulator&) = delete;
    ~Emulator();

    // Starts `cmd` (program, then arguments). False with `error` set if it cannot.
    // The process dies with this one, however this one ends (a crash, a kill):
    // on Windows it is put in a kill-on-close job object; on Linux it is
    // started through childTrampoline with a parent-death signal. macOS has
    // no such mechanism here: a player outlives an editor that crashes.
    bool start(const std::vector<std::string>& cmd, std::string* error);
    // Starts the system's command shell (sh, cmd.exe) in `dir`, reading its
    // commands from write(). Not a terminal: programs that draw a screen or
    // ask for a password do not work in it. What it started ends with it,
    // whether stop() ends it or it exits by itself.
    bool startShell(const std::string& dir, std::string* error);
    // Sends `text` to a shell's input. False when it cannot take it.
    bool write(const std::string& text);
    // Call first thing in main() of a program that uses start(): true when
    // this process is start()'s trampoline (Linux, macOS for a shell), with `exitCode` to return
    // if it could not become the real program. Never true elsewhere.
    static bool childTrampoline(int argc, char** argv, int* exitCode);
    // Call once a frame: collects output and notices the process exiting.
    void poll();
    void stop();
    bool running() const { return m_proc != nullptr; }
    // Process id while running, 0 otherwise.
    int64_t pid() const;
    // Exit code of the last run once it has ended.
    const std::optional<int>& exitCode() const { return m_exit; }
    // The last lines it printed, oldest first.
    const std::deque<std::string>& output() const { return m_lines; }
    // Lines printed since start(), including those output() has dropped.
    uint64_t lineCount() const { return m_total; }
    // What it printed since the last line end (a prompt, a question).
    const std::string& partial() const { return m_partial; }
    // Adds a line of the editor's own to the output, as if printed (start() clears it).
    void note(const std::string& line);

  private:
    bool launch(const std::vector<std::string>& cmd, const char* dir, bool shell, std::string* error);
    void killTree(bool force);
    void hangUp();
    int endCode(int code);
    void endLine();
    void drain();
    void addText(const char* data, size_t n);
    SDL_Process* m_proc = nullptr;
    void* m_job = nullptr;     // Windows: the shell's job object
    void* m_handle = nullptr;  // Windows: the shell's process, for its exit code
    bool m_shell = false;
    std::optional<int> m_exit;
    std::deque<std::string> m_lines;
    std::string m_partial;
    bool m_restart = false;  // a \r came last
    uint64_t m_total = 0;
};
