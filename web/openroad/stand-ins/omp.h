// OpenMP for one thread, which Emscripten has no library of: the loops marked for it run in turn
// ponytail: detailed routing is the one that would gain; a team on Emscripten's threads behind clang's calls (__kmpc_fork_call and what it needs) is the way up
#pragma once
static inline int omp_get_thread_num() { return 0; }
static inline int omp_get_num_threads() { return 1; }
static inline int omp_get_max_threads() { return 1; }
static inline void omp_set_num_threads(int) {}
