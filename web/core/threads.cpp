// The C++ library's threads, kept and used again. A thread that ends goes back to the module's pool (PTHREAD_POOL_SIZE) by a message to the thread the module was
// started on, which reads it only when the command it is carrying out is over: a command that starts ten threads a hundred times would be out of them after the
// second. So a thread does not end here: it waits for the next function. (Its thread_local objects live on with it.) Threads started with attributes, as Qt's, are
// left alone.
#include <cerrno>
#include <deque>
#include <pthread.h>

namespace {
struct Host {
    enum { kFree, kBusy, kDone } state = kBusy;  // done: its function is, and nobody has joined it yet
    bool detached = false;
    void* (*work)(void*) = nullptr;
    void* with = nullptr;
    pthread_t id{};
    pthread_cond_t turn = PTHREAD_COND_INITIALIZER;
};
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
std::deque<Host>& hosts() { static auto& all = *new std::deque<Host>; return all; }

void* live(void* p) {
    Host& h = *(Host*)p;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (h.state != Host::kBusy) pthread_cond_wait(&h.turn, &lock);
        auto* const work = h.work;
        void* const with = h.with;
        pthread_mutex_unlock(&lock);
        work(with);
        pthread_mutex_lock(&lock);
        h.state = h.detached ? Host::kFree : Host::kDone;
        pthread_cond_broadcast(&h.turn);
        pthread_mutex_unlock(&lock);
    }
}
Host* hostOf(pthread_t id) {
    for (Host& h : hosts()) if (h.state != Host::kFree && pthread_equal(h.id, id)) return &h;
    return nullptr;
}
}  // namespace

extern "C" {
int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int __real_pthread_join(pthread_t, void**);
int __real_pthread_detach(pthread_t);

int __wrap_pthread_create(pthread_t* out, const pthread_attr_t* how, void* (*work)(void*), void* with) {
    if (how) return __real_pthread_create(out, how, work, with);
    pthread_mutex_lock(&lock);
    Host* h = nullptr;
    for (Host& x : hosts()) if (x.state == Host::kFree && x.id) { h = &x; break; }
    const bool fresh = !h;
    if (fresh) h = &hosts().emplace_back();
    h->work = work, h->with = with, h->detached = false, h->state = Host::kBusy;
    if (!fresh) pthread_cond_broadcast(&h->turn);
    pthread_mutex_unlock(&lock);
    if (fresh) {
        pthread_t id{};
        const int failed = __real_pthread_create(&id, nullptr, live, h);
        pthread_mutex_lock(&lock);
        if (failed) h->state = Host::kFree;  // (without an id: never taken)
        else h->id = id;
        pthread_mutex_unlock(&lock);
        if (failed) return failed;
    }
    *out = h->id;
    return 0;
}
int __wrap_pthread_join(pthread_t id, void** result) {
    pthread_mutex_lock(&lock);
    Host* const h = hostOf(id);
    if (h) {
        while (h->state != Host::kDone) pthread_cond_wait(&h->turn, &lock);
        h->state = Host::kFree;
    }
    pthread_mutex_unlock(&lock);
    if (!h) return __real_pthread_join(id, result);
    if (result) *result = nullptr;
    return 0;
}
int __wrap_pthread_detach(pthread_t id) {
    pthread_mutex_lock(&lock);
    Host* const h = hostOf(id);
    if (h) {
        if (h->state == Host::kDone) h->state = Host::kFree;
        else h->detached = true;
    }
    pthread_mutex_unlock(&lock);
    return h ? 0 : __real_pthread_detach(id);
}
}
