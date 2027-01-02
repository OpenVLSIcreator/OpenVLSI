#pragma once
// What a process has used: its time. (Its memory comes from Windows itself: utl/src/mem_stats.cpp)
#include <ctime>
#include <sys/time.h>
#define RUSAGE_SELF 0
struct rusage {
    timeval ru_utime, ru_stime;
    long ru_maxrss;
};
inline int getrusage(int, rusage* r) {
    const clock_t now = clock();
    *r = {};
    r->ru_utime.tv_sec = long(now / CLOCKS_PER_SEC);
    r->ru_utime.tv_usec = long(now % CLOCKS_PER_SEC) * (1000000 / CLOCKS_PER_SEC);
    return 0;
}
