// Read before each of Icarus' files. A program of its asks the system for another (system, popen) and for shared libraries (dlopen): a page has neither, so
// the first go to the page (icarus.js) and the second to what is linked in (plugins.cpp).
#pragma once
#include <emscripten/em_asm.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif
void* ov_dlopen(const char* name, int flags);
void* ov_dlsym(void* library, const char* name);
static inline int ov_dlclose(void* library) { return (void)library, 0; }
static inline char* ov_dlerror(void) { return (char*)"it is not among those linked in"; }
// The exit code as wait gives it
static inline int ov_system(const char* command) { return fflush(NULL), EM_ASM_INT({ return Module.shell(UTF8ToString($0)) << 8; }, command); }
static inline FILE* ov_popen(const char* command, const char* mode) {
    char line[8192];
    (void)mode;
    snprintf(line, sizeof line, "%s > \"/tmp/.said\"", command);
    ov_system(line);
    return fopen("/tmp/.said", "r");
}
// The simulator's loop asks this now and then: whether the page's Stop was pressed
static inline int ov_stopped(void) {
    static unsigned n = 0;
    return (++n & 0x3fff) == 0 && EM_ASM_INT({ return Module.stopped && Module.stopped() ? 1 : 0; });
}
#ifdef __cplusplus
}
#endif
#define dlopen ov_dlopen
#define dlsym ov_dlsym
#define dlclose ov_dlclose
#define dlerror ov_dlerror
#define system ov_system
#define popen ov_popen
#define pclose fclose
