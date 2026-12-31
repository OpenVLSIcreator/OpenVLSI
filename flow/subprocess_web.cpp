// A browser starts no processes. TreeSPICE is linked into the module and runs here as a call; KLayout is a module of its own, which the page's worker
// lends (Module.tools, web/studio/core-worker.js); any other tool is refused with what to do instead.
#include "subprocess.h"

#include "acutesim_engine/engine_api/engine_callbacks.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>

#include <emscripten/em_asm.h>
#include <fcntl.h>
#include <unistd.h>

int treespice_main(int argc, char** argv);  // acutesim_engine/cli/engine_cli_main.cpp's main, renamed by web/core

namespace acutesim::orchestration {

namespace fs = std::filesystem;

Subprocess::Subprocess(const std::string& command, const std::vector<std::string>& args) : command_(command), args_(args) {}
void Subprocess::setWorkingDirectory(const std::string& path) { workDir_ = path; }
void Subprocess::setEnvironment(const std::map<std::string, std::string>& env) { env_ = env; }
void Subprocess::setTimeout(std::chrono::milliseconds timeout) { timeout_ = timeout; }
void Subprocess::setCancelFlag(const std::atomic<bool>* cancel) { cancel_ = cancel; }
SubprocessResult Subprocess::run() { return runWithStreaming(nullptr, nullptr); }

namespace {
// What goes to a descriptor while this stands goes to a file of its own; text() ends it
class Caught {
public:
    Caught(int fd, std::string file) : fd_(fd), file_(std::move(file)), was_(dup(fd)) {
        const int to = open(file_.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0600);
        dup2(to, fd_);
        close(to);
    }
    std::string text() {
        dup2(was_, fd_);
        close(was_);
        std::ifstream in(file_, std::ios::binary);
        const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::error_code ignored;
        fs::remove(file_, ignored);
        return all;
    }

private:
    int fd_;
    std::string file_;
    int was_;
};

// A tool of the worker's: its exit code, with what it said in the file `said`; -1 where it has none of that name. On the module's own thread, as its files are
int lent(const std::string& tool, const std::vector<std::string>& args, const std::string& dir, const std::string& said) {
    std::string words;
    for (const auto& a : args) words += a + '\n';
    return MAIN_THREAD_EM_ASM_INT({
        const run = Module.tools && Module.tools[UTF8ToString($0)];
        if (!run) return -1;
        const r = run(UTF8ToString($1).split("\n").slice(0, -1), UTF8ToString($2));
        FS.writeFile(UTF8ToString($3), r.said);
        return r.code;
    }, tool.c_str(), words.c_str(), dir.c_str(), said.c_str());
}

void flushAll() {
    std::cout.flush(), std::cerr.flush(), std::clog.flush();
    std::fflush(nullptr);
}
}  // namespace

SubprocessResult Subprocess::runWithStreaming(OutputCallback stdoutCb, OutputCallback stderrCb) {
    SubprocessResult r;
    const std::string tool = fs::path(command_).filename().string();
    if (tool == "klayout") {
        const std::string said = "/tmp/.klayout.out";
        std::error_code none;
        fs::create_directories("/tmp", none);
        if (const int code = lent(tool, args_, workDir_, said); code >= 0) {
            std::ifstream in(said, std::ios::binary);
            r.exit_code = code;
            r.stdout_output.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (stdoutCb && !r.stdout_output.empty()) stdoutCb(r.stdout_output);
            return r;
        }
    }
    if (tool != "treespice") {
        r.exit_code = 127;
        r.stderr_output = tool + " does not run in the browser: use the desktop app for this step\n";
        if (stderrCb) stderrCb(r.stderr_output);
        return r;
    }
    // ponytail: one simulation at a time, as the working directory and the output are the whole module's; a module of its own per simulation lifts both
    static std::mutex one;
    const std::lock_guard<std::mutex> hold(one);
    const auto stopped = [&] { return (cancel_ && *cancel_) || stopAll(); };  // stopAll: the page's Stop (web/core/bridge.cpp)
    if (stopped()) {
        r.cancelled = true;
        return r;
    }
    std::error_code ec;
    const fs::path was = fs::current_path(ec);
    if (!workDir_.empty()) fs::current_path(workDir_, ec);
    std::vector<std::string> words{command_};
    words.insert(words.end(), args_.begin(), args_.end());
    std::vector<char*> argv;
    for (auto& w : words) argv.push_back(w.data());
    argv.push_back(nullptr);
    fs::create_directories("/tmp", ec);
    flushAll();
    Caught out(1, "/tmp/.treespice.out"), err(2, "/tmp/.treespice.err");
    std::string threw;
    try {
        r.exit_code = treespice_main((int)words.size(), argv.data());
    } catch (const std::exception& e) {
        r.exit_code = 1, threw = std::string(e.what()) + "\n";
    }
    flushAll();
    r.stderr_output = err.text() + threw;
    r.stdout_output = out.text();
    fs::current_path(was, ec);
    if (stopped()) r.cancelled = true;
    if (stdoutCb && !r.stdout_output.empty()) stdoutCb(r.stdout_output);
    if (stderrCb && !r.stderr_output.empty()) stderrCb(r.stderr_output);
    return r;
}

}  // namespace acutesim::orchestration
