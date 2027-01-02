/* magic.exe: Magic without its window, for scripts: magic -dnull -noconsole [-rcfile file] script.tcl [arguments], as its shell script magic.sh starts it elsewhere.
   Its library, a shared one there, is in this program; the files it reads are in ../lib/magic (CAD_ROOT names another place). */
#include <tcl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int Tclmagic_Init(Tcl_Interp*);

static int start(Tcl_Interp* tcl) {
    char rc[4096];
    if (Tcl_Init(tcl) == TCL_ERROR) return TCL_ERROR;
    Tcl_StaticPackage(NULL, "Tclmagic", Tclmagic_Init, NULL);
    /* magic.tcl loads it as a file beside itself */
    if (Tcl_Eval(tcl, "rename load load_file\n"
                      "proc load { args } {\n"
                      "  if { [string match *tclmagic* $args] } { return [uplevel #0 { load_file {} Tclmagic }] }\n"
                      "  uplevel 1 [list load_file {*}$args]\n"
                      "}\n") != TCL_OK) return TCL_ERROR;
    snprintf(rc, sizeof rc, "%s/magic/tcl/magic.tcl", getenv("CAD_ROOT"));
    Tcl_SetVar(tcl, "tcl_rcFileName", rc, TCL_GLOBAL_ONLY);
    Tcl_SetVar(tcl, "batch_mode", "true", TCL_GLOBAL_ONLY);
    return TCL_OK;
}

static void slashes(char* s) {
    for (; *s; ++s) if (*s == '\\') *s = '/';
}

int main(int argc, char** argv) {
    static char root[4096 + 16];
    char** given = calloc(argc + 2, sizeof *given);
    int k;
    Tcl_FindExecutable(argv[0]);
    if (!getenv("CAD_ROOT")) {
        char* at;
        snprintf(root, sizeof root, "CAD_ROOT=%.4000s", Tcl_GetNameOfExecutable());
        slashes(root);
        for (k = 0; k < 2; ++k) if ((at = strrchr(root, '/'))) *at = 0;  /* bin/magic.exe */
        strcat(root, "/lib");
        putenv(root);
    }
    /* as magic.sh has it: what scripts count their arguments from */
    given[0] = argv[0];
    given[1] = "-nowrapper";
    for (k = 1; k < argc; ++k) {
#ifdef _WIN32
        slashes(argv[k]);
#endif
        given[k + 1] = argv[k];
    }
    Tcl_Main(argc + 1, given, start);
    return 0;
}
