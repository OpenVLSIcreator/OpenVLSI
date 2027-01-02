#pragma once
// The few names of POSIX that the tests use and Windows lacks; included by the compiler's own option (CMakeLists.txt)
#include <process.h>
#include <stdlib.h>

#include <cstdlib>
#include <string>

inline int setenv(const char* name, const char* value, int) { return _putenv_s(name, value); }
inline int setenv(const char* name, const wchar_t* value, int) {  // a path's c_str()
    std::string bytes(wcstombs(nullptr, value, 0), '\0');
    wcstombs(bytes.data(), value, bytes.size());
    return _putenv_s(name, bytes.c_str());
}
inline int unsetenv(const char* name) { return _putenv_s(name, ""); }

// system() gives its line to cmd.exe, and the tests' are a shell's
namespace std {
inline int shellLine(const char* line) {
    std::string quoted = "\"";
    for (const char* c = line; *c; ++c) quoted += *c == '"' || *c == '\\' ? std::string("\\") + *c : std::string(1, *c);
    return int(_spawnlp(_P_WAIT, "sh", "sh", "-c", (quoted + "\"").c_str(), nullptr));
}
}  // namespace std
#define system shellLine
