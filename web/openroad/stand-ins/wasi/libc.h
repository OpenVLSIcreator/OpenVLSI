// What Yosys asks of another WebAssembly library to turn a stream aside
#pragma once
#include <unistd.h>
static inline int __wasilibc_fd_renumber(int from, int to) { return dup2(from, to); }
