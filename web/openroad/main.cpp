// openroad script.tcl [-log file] [-metrics file]: OpenROAD for a page, which runs a script and ends
#include "ord/OpenRoad.hh"
#include "ord/InitOpenRoad.hh"
#include "ord/Tech.h"
#include "tcl.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    const char *script = nullptr, *log = nullptr, *metrics = nullptr;
    for (int k = 1; k < argc; ++k) {
        if (!std::strcmp(argv[k], "-log") && k + 1 < argc) log = argv[++k];
        else if (!std::strcmp(argv[k], "-metrics") && k + 1 < argc) metrics = argv[++k];
        else if (argv[k][0] != '-') script = argv[k];
    }
    setenv("TCL_LIBRARY", "/tcl8.6", 1);
    Tcl_FindExecutable(argv[0]);
    Tcl_Interp* tcl = Tcl_CreateInterp();
    if (Tcl_Init(tcl) != TCL_OK) return std::fprintf(stderr, "Tcl: %s\n", Tcl_GetStringResult(tcl)), 1;
    new ord::Tech(tcl);  // makes the application
    ord::initOpenRoad(tcl, log, metrics, true);
    if (!script) return std::printf("OpenROAD %s\n", ord::OpenRoad::getVersion()), 0;
    const int done = Tcl_EvalFile(tcl, script);
    if (done != TCL_OK) std::fprintf(stderr, "%s\n", Tcl_GetVar(tcl, "errorInfo", TCL_GLOBAL_ONLY));
    std::fflush(nullptr);
    Tcl_Exit(done == TCL_OK ? 0 : 1);  // the metrics are written as it goes
}
