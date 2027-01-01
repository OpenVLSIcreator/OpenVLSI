// What clang makes of OpenMP's loops (__kmpc_...), for OpenROAD's detailed router in a page: a team on Emscripten's threads. The page starts those before the
// program, which blocks the thread it runs on (flow.js): as many as -threads says, less the program's own.
// ponytail: the constructs the router has: parallel, for (static and dynamic), critical; one loop a region, and a region within one runs in turn. What needs more
// (a reduction, a barrier) does not link. LLVM's own library, which Emscripten's later versions bring, is the way up
#include "omp.h"

#include <emscripten.h>
#include <emscripten/threading.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <pthread.h>
#include <utility>

namespace {
using Work = void (*)(int*, int*, ...);
constexpr int kArgs = 24, kThreads = 64;
struct Loop { std::atomic<long long> next{0}; long long last = 0, step = 1, chunk = 1; };
int asked = 1, started = 0;           // the most threads a region may have, and the helpers there are
unsigned since[kThreads];             // a helper's first turn is the one after this
std::mutex one, opening, inside;      // one region at a time; its loop's start; all critical sections, whatever their names
std::atomic<unsigned> turn{0}, left{0};
struct { Work work; void* args[kArgs]; int count, size; bool open; Loop loop; } region;
thread_local int self = 0, team = 1;  // within a region
thread_local Loop own;                // of a region of one thread

void wait(std::atomic<unsigned>& x, unsigned was) {
    while (x.load() == was) emscripten_futex_wait(&x, was, INFINITY);
}
template <size_t> using Arg = void*;
template <size_t... I> void call(Work f, void** a, std::index_sequence<I...>) {
    int id = self, zero = 0;
    reinterpret_cast<void (*)(int*, int*, Arg<I>...)>(f)(&id, &zero, a[I]...);
}
template <int N = 0> void run(Work f, void** a, int count) {  // WebAssembly calls a function with exactly the arguments it has
    if (count == N) call(f, a, std::make_index_sequence<N>{});
    else if constexpr (N < kArgs) run<N + 1>(f, a, count);
    else __builtin_trap();
}
// A helper that ends by a trap (its stack is full, say) would leave the others waiting for it: what it ends by is kept, and the program ends with that
char wrong[400];
std::atomic<unsigned> failed{0};
extern "C" EMSCRIPTEN_KEEPALIVE void ov_helper_work() { run(region.work, region.args, region.count); }
EM_JS_DEPS(helper_work, "$stringToUTF8");
EM_JS(int, helper_work, (char* said, int room), {
    try { _ov_helper_work(); return 0; } catch (e) { stringToUTF8(String(e?.stack ?? e), said, room); return 1; }
});
void* helper(void* id) {
    self = (int)(long)id;
    for (unsigned seen = since[self];;) {
        wait(turn, seen);
        seen = turn.load();
        if (self < region.size) {
            team = region.size;
            char said[sizeof wrong];
            if (helper_work(said, sizeof said) && !failed.exchange(1)) std::copy(said, said + sizeof said, wrong);
            team = 1;
        }
        if (--left == 0) emscripten_futex_wake(&left, INT_MAX);
    }
}
template <class T, class S> void open(T from, T to, S step, S chunk) {
    Loop* l = &own;
    std::unique_lock<std::mutex> hold(opening, std::defer_lock);
    if (team > 1) {
        hold.lock();
        if (region.open) return;
        region.open = true;
        l = &region.loop;
    }
    l->next = (long long)from; l->last = (long long)to; l->step = (long long)step; l->chunk = std::max<long long>(1, (long long)chunk);
}
template <class T, class S> int next(int* last, T* from, T* to, S* step) {
    Loop& l = team > 1 ? region.loop : own;
    const long long by = l.step * l.chunk, a = l.next.fetch_add(by), b = a + by - l.step;
    if (l.step > 0 ? a > l.last : a < l.last) return 0;
    const bool end = l.step > 0 ? b + l.step > l.last : b + l.step < l.last;
    *from = (T)a; *to = (T)(end ? l.last : b); *step = (S)l.step;
    if (last) *last = end;
    return 1;
}
template <class T, class S> void share(int how, int* last, T* from, T* to, S* stride, S step, S chunk) {  // 33: in chunks by turns; else a piece each
    const long long a = *from, b = *to, n = step > 0 ? (b < a ? 0 : (b - a) / step + 1) : (b > a ? 0 : (a - b) / -(long long)step + 1);
    const long long each = how == 33 ? std::max<long long>(1, chunk) : n / team + (self < n % team), before = how == 33 ? self * each : self * (n / team) + std::min<long long>(self, n % team);
    *stride = (S)(how == 33 ? each * team * step : std::max<long long>(n, 1) * step);
    *from = (T)(a + before * step); *to = (T)(a + (before + each - 1) * step);
    if (last) *last = n > 0 && (how == 33 ? self == (n - 1) / each % team : before + each == n && each > 0);
}
}  // namespace

int omp_most = 1;  // the threads the page has for this program, as -threads says: the router asks for two to see whether there are any

extern "C" {
int omp_get_thread_num() { return self; }
int omp_get_num_threads() { return team; }
int omp_get_max_threads() { return asked; }
void omp_set_num_threads(int n) { asked = std::clamp(n, 1, std::min(omp_most, kThreads)); }

int __kmpc_global_thread_num(void*) { return self; }
void __kmpc_push_num_threads(void*, int, int n) { omp_set_num_threads(n); }
void __kmpc_fork_call(void*, int count, Work work, ...) {
    void* args[kArgs];
    if (count > kArgs) __builtin_trap();
    va_list list;
    va_start(list, work);
    for (int k = 0; k < count; ++k) args[k] = va_arg(list, void*);
    va_end(list);
    if (asked < 2 || team > 1 || !one.try_lock()) {
        const int wasSelf = std::exchange(self, 0), wasTeam = std::exchange(team, 1);
        run(work, args, count);
        self = wasSelf; team = wasTeam;
        return;
    }
    for (pthread_t t; started < asked - 1; ++started) {
        pthread_attr_t how;
        pthread_attr_init(&how);
        pthread_attr_setstacksize(&how, 8 << 20);
        pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
        since[started + 1] = turn.load();
        if (pthread_create(&t, &how, helper, (void*)(long)(started + 1))) break;
    }
    std::copy(args, args + count, region.args);
    region.work = work; region.count = count; region.size = std::min(asked, started + 1); region.open = false;
    left = (unsigned)started;
    ++turn;
    emscripten_futex_wake(&turn, INT_MAX);
    team = region.size;
    run(work, args, count);
    for (unsigned n; (n = left.load());) wait(left, n);
    if (failed.load()) std::fprintf(stderr, "[ERROR] a thread of it ended: %s\n", wrong), std::abort();
    team = 1;
    one.unlock();
}
#define LOOPS(name, T, S)                                                                                                                     \
    void __kmpc_dispatch_init_##name(void*, int, int, T from, T to, S step, S chunk) { open(from, to, step, chunk); }                 \
    int __kmpc_dispatch_next_##name(void*, int, int* last, T* from, T* to, S* step) { return next(last, from, to, step); }                     \
    void __kmpc_for_static_init_##name(void*, int, int how, int* last, T* from, T* to, S* stride, S step, S chunk) { share(how, last, from, to, stride, step, chunk); }
LOOPS(4, int, int)
LOOPS(4u, unsigned, int)
LOOPS(8, long long, long long)
#undef LOOPS
void __kmpc_dispatch_deinit(void*, int) {}
void __kmpc_for_static_fini(void*, int) {}
void __kmpc_critical(void*, int, void*) { inside.lock(); }
void __kmpc_end_critical(void*, int, void*) { inside.unlock(); }
}
