#pragma once
// What differs between Windows and the others, outside of starting a program (flow/subprocess.cpp does that).
#include <QString>

#include <cstdint>
#include <string>

namespace host {

// Whether a process with this id runs, whoever started it
bool processAlive(std::int64_t pid);

// The user's own folder, or empty
std::string home();

// A program by name: on PATH, then where Homebrew, Linux and ~/eda/bin keep them. Empty when there is none
QString program(const QString& name);

// Python 3: OPENVLSI_PYTHON, or as program(). Empty when there is none
QString python();

}  // namespace host
