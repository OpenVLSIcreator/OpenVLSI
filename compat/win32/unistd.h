#pragma once
// Minimal Windows compatibility shim for POSIX <unistd.h> (getpid / access).
#include <io.h>
#include <process.h>

#ifndef F_OK
#define F_OK 0
#endif
#ifndef X_OK
#define X_OK 0
#endif
#ifndef R_OK
#define R_OK 4
#endif
#ifndef W_OK
#define W_OK 2
#endif

inline int getpid() { return _getpid(); }
