// Yosys' own source is built unchanged; where it starts its Tcl (Tcl_Init, by the linker's --wrap), its library is found in the program and exec is the page's
#include "exec.h"

#include <cstdlib>

extern "C" int __real_Tcl_Init(Tcl_Interp* tcl);
extern "C" int __wrap_Tcl_Init(Tcl_Interp* tcl) {
    setenv("TCL_LIBRARY", "/tcl8.6", 1);
    const int done = __real_Tcl_Init(tcl);
    Tcl_CreateObjCommand(tcl, "exec", askThePage, nullptr, nullptr);
    return done;
}

// read_rpc starts a program, which a page has none of
#include <cerrno>
#include <spawn.h>
extern "C" int posix_spawnp(pid_t*, const char*, const posix_spawn_file_actions_t*, const posix_spawnattr_t*, char* const*, char* const*) { return ENOSYS; }
