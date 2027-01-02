#pragma once
// The names of POSIX that OpenROAD's source uses and Windows lacks, in every file of it (CMakeLists.txt)
#include <cstdint>
#include <cstdlib>
#include <ctime>
using uint = unsigned int;
using ushort = unsigned short;
using ulong = unsigned long;
inline int setenv(const char* name, const char* value, int) { return _putenv_s(name, value); }
inline int unsetenv(const char* name) { return _putenv_s(name, ""); }
