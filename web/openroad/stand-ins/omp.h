// OpenMP, as far as OpenROAD asks: where it is compiled for threads, those of omp.cpp; elsewhere the loops marked for it run in turn
#pragma once
#ifdef _OPENMP
#ifdef __cplusplus
extern "C" {
#endif
int omp_get_thread_num();
int omp_get_num_threads();
int omp_get_max_threads();
void omp_set_num_threads(int);
#ifdef __cplusplus
}
#endif
#else
static inline int omp_get_thread_num() { return 0; }
static inline int omp_get_num_threads() { return 1; }
static inline int omp_get_max_threads() { return 1; }
static inline void omp_set_num_threads(int) {}
#endif
