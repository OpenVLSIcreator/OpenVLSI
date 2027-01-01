#include <emscripten/threading.h>

#include <algorithm>
#include <cerrno>

extern "C" {
// Every wait of a program with threads, for a lock or another thread too: linked with
// -Wl,--wrap=emscripten_futex_wait, into the engine and into OpenROAD. What only its first thread can do, files and the log, it does for the others as it begins to
// wait, and then sleeps: one that asks a moment later, with the lock the first one wants, would wait for good. So that one looks again each millisecond
int __real_emscripten_futex_wait(volatile void*, uint32_t, double);
int __wrap_emscripten_futex_wait(volatile void* at, uint32_t was, double ms) {
    if (!emscripten_is_main_runtime_thread()) return __real_emscripten_futex_wait(at, was, ms);
    for (;; ms -= 1.0) {
        const int r = __real_emscripten_futex_wait(at, was, std::min(ms, 1.0));
        if (r != -ETIMEDOUT || ms <= 1.0) return r;
    }
}
}
