#pragma once
// What differs between Windows and the others, outside of starting a program (flow/subprocess.cpp does that).
#include <QString>

#include <cstdint>
#include <filesystem>
#include <string>

namespace host {

// Whether a process with this id runs, whoever started it
bool processAlive(std::int64_t pid);

// The user's own folder, or empty
std::string home();

// A program that came with this one, beside it
std::string beside(const std::string& name);

// A file of the chip tools' folder: in ~/eda when it has it, else in what came with the app (eda beside its bin: packaging/windows/tools.sh), else where it would be in ~/eda
std::string eda(const std::string& file);

// A program by name: on PATH, then where Homebrew, Linux and the chip tools' folder keep them. Empty when there is none
QString program(const QString& name);

// `link`, a second name of the folder `target` beside it
void linkDirectory(const std::filesystem::path& target, const std::filesystem::path& link);

// A tool's text file whole, its lines ended by \n alone: a program of Windows ends them with \r\n. Empty when there is none
std::string textOf(const std::filesystem::path& file);

// Renames `made` to `file`, in place of what has that name: a reader finds the one or the other. Windows refuses while somebody reads the old one, so there it waits for that
void replaceFile(const std::filesystem::path& made, const std::filesystem::path& file);

// Python 3: OPENVLSI_PYTHON, or as program(). Empty when there is none
QString python();

}  // namespace host
