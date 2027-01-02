#include "flow/host.h"

#include "flow/subprocess.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#endif

namespace host {

bool processAlive(std::int64_t pid) {
    if (pid <= 0) return false;
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
#else
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

std::string home() {
    for (const char* name : {"HOME", "USERPROFILE"})
        if (const char* at = std::getenv(name); at && *at) return at;
    return "";
}

std::string beside(const std::string& name) {
#ifdef _WIN32
    return (QCoreApplication::applicationDirPath() + "/" + QString::fromStdString(name) + ".exe").toStdString();
#else
    return (QCoreApplication::applicationDirPath() + "/" + QString::fromStdString(name)).toStdString();
#endif
}

std::string eda(const std::string& file) {
    const std::string own = home() + "/eda/" + file;
    std::error_code ec;
    if (std::filesystem::exists(own, ec) || !QCoreApplication::instance()) return own;
    const std::string came = QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../eda/" + QString::fromStdString(file)).toStdString();
    return std::filesystem::exists(came, ec) ? came : own;
}

QString program(const QString& name) {
    const QString exe = QStandardPaths::findExecutable(name);
    return exe.isEmpty() ? QStandardPaths::findExecutable(name, {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", QString::fromStdString(home()) + "/eda/bin", QString::fromStdString(eda("bin")), QString::fromStdString(eda("klayout"))}) : exe;
}

void linkDirectory(const std::filesystem::path& target, const std::filesystem::path& link) {
#ifdef _WIN32  // a symbolic link asks for an administrator there, a junction does not
    const auto made = acutesim::orchestration::Subprocess("cmd.exe", {"/c", "mklink", "/J", link.string(), target.string()}).run();
    if (made.exit_code != 0) throw std::runtime_error("cannot link " + link.string() + " to " + target.string() + ": " + made.stderr_output);
#else
    std::filesystem::create_directory_symlink(target.filename(), link);
#endif
}

std::string textOf(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    size_t to = 0;
    for (size_t from = 0; from < text.size(); ++from)
        if (!(text[from] == '\r' && from + 1 < text.size() && text[from + 1] == '\n')) text[to++] = text[from];
    text.resize(to);
    return text;
}

void replaceFile(const std::filesystem::path& made, const std::filesystem::path& file) {
#ifdef _WIN32
    std::error_code ec;
    for (int k = 0; k < 100; ++k) {
        std::filesystem::rename(made, file, ec);
        if (!ec) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
#endif
    std::filesystem::rename(made, file);
}

QString python() {
    if (const QString own = qEnvironmentVariable("OPENVLSI_PYTHON"); !own.isEmpty()) return own;
#ifdef _WIN32
    qputenv("PYTHONUTF8", "1");  // what it reads and prints is UTF-8, as elsewhere
    for (const char* name : {"python3", "python", "py"})
        if (const QString exe = program(name); !exe.isEmpty() && !exe.contains("WindowsApps", Qt::CaseInsensitive)) return exe;  // (that one is not Python: it opens the Store)
    return {};
#else
    return program("python3");
#endif
}

}  // namespace host
