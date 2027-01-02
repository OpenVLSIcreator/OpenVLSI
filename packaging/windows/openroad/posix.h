#pragma once
// The names of POSIX that OpenROAD's source uses and Windows lacks, in every file of it (CMakeLists.txt); headers/ has its headers by their own names
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
using uint = unsigned int;
using ushort = unsigned short;
using ulong = unsigned long;
inline int setenv(const char* name, const char* value, int) { return _putenv_s(name, value); }
inline int unsetenv(const char* name) { return _putenv_s(name, ""); }

struct sigaction {
    void (*sa_handler)(int);
    int sa_mask, sa_flags;
};
inline int sigemptyset(int* set) { return *set = 0; }
inline int sigaction(int which, const struct sigaction* now, struct sigaction* was) {
    void (*const before)(int) = now ? signal(which, now->sa_handler) : SIG_DFL;
    if (was) *was = {before, 0, 0};
    return before == SIG_ERR ? -1 : 0;
}
