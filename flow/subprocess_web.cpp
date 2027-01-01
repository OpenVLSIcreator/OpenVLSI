// A browser starts no processes. TreeSPICE is linked into the module and runs here as a call; KLayout and Icarus are modules of their own, which the page's
// worker lends (Module.tools, web/studio/core-worker.js); any other tool is refused with what to do instead.
#include "subprocess.h"

#include "acutesim_engine/engine_api/engine_callbacks.h"

#include <atomic>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <streambuf>

#include <emscripten/em_asm.h>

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
// What a thread writes to std::cerr while it runs a simulation is that simulation's
thread_local std::string* heard = nullptr;
class PerThread : public std::streambuf {
public:
    PerThread() : was_(std::cerr.rdbuf(this)) {}

private:
    int overflow(int c) override {
        if (c == traits_type::eof()) return 0;
        const char one = char(c);
        return xsputn(&one, 1) == 1 ? c : traits_type::eof();
    }
    std::streamsize xsputn(const char* s, std::streamsize n) override {
        if (!heard) return was_->sputn(s, n);
        heard->append(s, size_t(n));
        return n;
    }
    int sync() override { return heard ? 0 : was_->pubsync(); }
    std::streambuf* was_;
};

std::string taken(const std::string& file) {  // what it holds, and it is gone
    std::ifstream in(file, std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::error_code none;
    std::filesystem::remove(file, none);
    return all;
}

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

}  // namespace

SubprocessResult Subprocess::runWithStreaming(OutputCallback stdoutCb, OutputCallback stderrCb) {
    SubprocessResult r;
    const std::string tool = fs::path(command_).filename().string();
    static std::atomic<int> calls{0};
    const std::string said = "/tmp/.tool." + std::to_string(++calls);  // (its own: several threads may each have one run)
    if (tool != "treespice") {
        std::error_code none;
        fs::create_directories("/tmp", none);
        if (const int code = lent(tool, args_, workDir_, said); code >= 0) {
            r.exit_code = code;
            r.cancelled = code != 0 && ((cancel_ && *cancel_) || stopAll());  // the page's Stop
            r.stdout_output = taken(said);
            if (stdoutCb && !r.stdout_output.empty()) stdoutCb(r.stdout_output);
            return r;
        }
        r.exit_code = 127;
        r.stderr_output = tool + " does not run in the browser: use the desktop app for this step\n";
        if (stderrCb) stderrCb(r.stderr_output);
        return r;
    }
    // Several may run at once, one a thread: all paths in a netlist start from its own folder, so the module's working directory is nobody's
    const auto stopped = [&] { return (cancel_ && *cancel_) || stopAll(); };  // stopAll: the page's Stop (web/core/bridge.cpp)
    if (stopped()) {
        r.cancelled = true;
        return r;
    }
    std::vector<std::string> words{command_, "-o", said};
    words.insert(words.end(), args_.begin(), args_.end());
    std::vector<char*> argv;
    for (auto& w : words) argv.push_back(w.data());
    argv.push_back(nullptr);
    std::error_code none;
    fs::create_directories("/tmp", none);
    static PerThread errors;
    heard = &r.stderr_output;
    try {
        r.exit_code = treespice_main((int)words.size(), argv.data());
    } catch (const std::exception& e) {
        r.exit_code = 1, r.stderr_output += std::string(e.what()) + "\n";
    }
    heard = nullptr;
    r.stdout_output = taken(said);
    if (stopped()) r.cancelled = true;
    if (stdoutCb && !r.stdout_output.empty()) stdoutCb(r.stdout_output);
    if (stderrCb && !r.stderr_output.empty()) stderrCb(r.stderr_output);
    return r;
}

}  // namespace acutesim::orchestration
