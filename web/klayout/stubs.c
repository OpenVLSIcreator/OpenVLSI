/* What Ruby asks of Emscripten that needs the whole program rewritten to pause and resume (Asyncify). The decks do without: no deck uses a Fiber, and
   Ruby's collector stays off, as it cannot see a value that WebAssembly holds outside its memory.
   ponytail: a run keeps what it has thrown away, up to the 4 GB a page may have; Binaryen's spill-pointers on Ruby's own functions alone would end that */
#include <emscripten/fiber.h>
#include <emscripten/stack.h>
#include <stdlib.h>
void emscripten_scan_registers(em_scan_func f) { (void)f; }
void emscripten_fiber_init(emscripten_fiber_t* f, em_arg_callback_func e, void* a, void* s, size_t n, void* t, size_t m) { abort(); }
void emscripten_fiber_init_from_current_context(emscripten_fiber_t* f, void* t, size_t m) {}
void emscripten_fiber_swap(emscripten_fiber_t* a, emscripten_fiber_t* b) { abort(); }
#include <errno.h>
#include <pthread.h>
#include <time.h>
int pthread_timedjoin_np(pthread_t t, void** r, const struct timespec* until) { (void)t; (void)r; (void)until; return ETIMEDOUT; }  /* KLayout's; the decks run on one thread */
extern void __real_ruby_init(void);
extern unsigned long rb_gc_disable(void);
void __wrap_ruby_init(void) { __real_ruby_init(); rb_gc_disable(); }

/* Ruby's own extensions a deck requires (pathname, and logger and time through monitor and date), part of the program: a page loads no others */
extern void ruby_init_ext(const char* name, void (*init)(void));
extern void Init_pathname(void), Init_date_core(void), Init_monitor(void), Init_generator(void), Init_parser(void);
void Init_ext(void) {
    ruby_init_ext("pathname.so", Init_pathname);
    ruby_init_ext("date_core.so", Init_date_core);
    ruby_init_ext("monitor.so", Init_monitor);
    ruby_init_ext("json/ext/generator.so", Init_generator);
    ruby_init_ext("json/ext/parser.so", Init_parser);
}
/* The names of the encodings (Encoding::UTF_8): from the extension that has them, part of the program too */
extern void Init_encdb(void);
void Init_enc(void) { Init_encdb(); }
__attribute__((constructor)) static void options(void) { setenv("RUBYOPT", "--disable=gems,did_you_mean,error_highlight,syntax_suggest", 1); }

/* A deck may ask for threads, and this program has one: KLayout then does a job where it is asked to, as for a deck that asks for none. (Left to start
   threads that never come, it goes on without what they were to find.)
   ponytail: one core a deck; built with -pthread, Ruby too, it would have them all */
void* __real__ZN2tl7JobBaseC2Ei(void* self, int workers);
void __real__ZN2tl7JobBase15set_num_workersEi(void* self, int workers);
void* __wrap__ZN2tl7JobBaseC2Ei(void* self, int workers) { (void)workers; return __real__ZN2tl7JobBaseC2Ei(self, 0); }
void __wrap__ZN2tl7JobBase15set_num_workersEi(void* self, int workers) { (void)workers; __real__ZN2tl7JobBase15set_num_workersEi(self, 0); }
