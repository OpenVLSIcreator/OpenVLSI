// Tcl's exec, for a program that a page runs: the page does what the flow's scripts ask of the system (flow.js)
#pragma once
#include <tcl.h>

#include <fstream>
#include <iterator>
#include <string>

#include <emscripten/em_asm.h>

inline int askThePage(ClientData, Tcl_Interp* tcl, int count, Tcl_Obj* const words[]) {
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
