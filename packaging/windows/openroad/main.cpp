// openroad [-exit] [-no_init] [-no_splash] [-threads N|max] [-log file] [-metrics file] script.tcl: OpenROAD for Windows, which runs a script and ends
#include "ord/Design.h"
#include "ord/InitOpenRoad.hh"
#include "ord/OpenRoad.hh"
#include "ord/Tech.h"
#include "tcl.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

int main(int argc, char** argv) {
    const char *script = nullptr, *log = nullptr, *metrics = nullptr;
    int threads = 1;
    for (int k = 1; k < argc; ++k) {
        if (!std::strcmp(argv[k], "-log") && k + 1 < argc) log = argv[++k];
        else if (!std::strcmp(argv[k], "-metrics") && k + 1 < argc) metrics = argv[++k];
        else if (!std::strcmp(argv[k], "-threads") && k + 1 < argc) threads = std::strcmp(argv[++k], "max") ? std::atoi(argv[k]) : int(std::thread::hardware_concurrency());
        else if (!std::strcmp(argv[k], "-version")) return std::printf("%s\n", ord::OpenRoad::getVersion()), 0;
        else if (argv[k][0] != '-') script = argv[k];
    }
    if (!script) return std::fprintf(stderr, "usage: openroad [-threads N|max] [-log file] [-metrics file] script.tcl (this OpenROAD has no prompt and no window)\n"), 2;
    Tcl_FindExecutable(argv[0]);
    Tcl_Interp* tcl = Tcl_CreateInterp();
    if (Tcl_Init(tcl) != TCL_OK) return std::fprintf(stderr, "Tcl: %s\n", Tcl_GetStringResult(tcl)), 1;
    // the application, which the commands find by what they ask Tcl for
    Tcl_SetAssocData(tcl, "design", nullptr, new ord::Design(new ord::Tech(tcl)));
    ord::initOpenRoad(tcl, log, metrics, true);
    ord::OpenRoad::openRoad()->setThreadCount(threads > 0 ? threads : 1, false);
    const int done = Tcl_EvalFile(tcl, script);
    if (done != TCL_OK) std::fprintf(stderr, "%s\n", Tcl_GetVar(tcl, "errorInfo", TCL_GLOBAL_ONLY));
    std::fflush(nullptr);
    Tcl_Exit(done == TCL_OK ? 0 : 1);  // the metrics are written as it goes
}
