// openroad script.tcl [-log file] [-metrics file]: OpenROAD for a page, which runs a script and ends
#include "ord/OpenRoad.hh"
#include "ord/InitOpenRoad.hh"
#include "ord/Design.h"
#include "ord/Tech.h"
#include "tcl.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include <emscripten/em_asm.h>

namespace {
// Tcl's exec: the page does what the flow's scripts ask of the system (flow.js)
int exec(ClientData, Tcl_Interp* tcl, int count, Tcl_Obj* const words[]) {
    std::string line;
    for (int k = 1; k < count; ++k) line += std::string(Tcl_GetString(words[k])) + '\n';
    const int code = MAIN_THREAD_EM_ASM_INT({
        const r = Module.exec(UTF8ToString($0).split("\n").slice(0, -1));
        FS.writeFile("/tmp/.said", r.said);
        return r.code;
    }, line.c_str());
    std::ifstream in("/tmp/.said");
    std::string said((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!said.empty() && said.back() == '\n') said.pop_back();
    Tcl_SetObjResult(tcl, Tcl_NewStringObj(said.data(), (int)said.size()));
    return code ? TCL_ERROR : TCL_OK;
}
}  // namespace

int main(int argc, char** argv) {
    const char *script = nullptr, *log = nullptr, *metrics = nullptr;
    for (int k = 1; k < argc; ++k) {
        if (!std::strcmp(argv[k], "-log") && k + 1 < argc) log = argv[++k];
        else if (!std::strcmp(argv[k], "-metrics") && k + 1 < argc) metrics = argv[++k];
        else if (!std::strcmp(argv[k], "-threads") && k + 1 < argc) ++k;  // one, whatever is asked (stand-ins/omp.h)
        else if (argv[k][0] != '-') script = argv[k];
    }
    setenv("TCL_LIBRARY", "/tcl8.6", 1);
    Tcl_FindExecutable(argv[0]);
    Tcl_Interp* tcl = Tcl_CreateInterp();
    if (Tcl_Init(tcl) != TCL_OK) return std::fprintf(stderr, "Tcl: %s\n", Tcl_GetStringResult(tcl)), 1;
    Tcl_CreateObjCommand(tcl, "exec", exec, nullptr, nullptr);
    // the application, which the commands find by what they ask Tcl for
    Tcl_SetAssocData(tcl, "design", nullptr, new ord::Design(new ord::Tech(tcl)));
    ord::initOpenRoad(tcl, log, metrics, true);
    ord::OpenRoad::openRoad()->setThreadCount(1, false);
    if (!script) return std::printf("OpenROAD %s\n", ord::OpenRoad::getVersion()), 0;
    const int done = Tcl_EvalFile(tcl, script);
    if (done != TCL_OK) std::fprintf(stderr, "%s\n", Tcl_GetVar(tcl, "errorInfo", TCL_GLOBAL_ONLY));
    std::fflush(nullptr);
    Tcl_Exit(done == TCL_OK ? 0 : 1);  // the metrics are written as it goes
}
