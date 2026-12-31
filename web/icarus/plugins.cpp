// What Icarus' compiler and simulator load as shared libraries on a desktop, by the names of their files
#include <cstring>

extern "C" {
using Routine = void (*)();
extern Routine routines_of_system[], routines_of_v2005_math[], routines_of_va_math[], routines_of_v2009[], routines_of_vhdl_sys[], routines_of_vhdl_textio[];
#ifdef COMPILER
int target_design(struct ivl_design_s*);
const char* target_query(const char*);
static int looked_through(struct ivl_design_s*) { return 0; }  // null.tgt: the design is read and nothing written
#endif

namespace {
struct Library { const char* file; Routine* routines; };
const Library all[] = {{"system.vpi", routines_of_system}, {"v2005_math.vpi", routines_of_v2005_math}, {"va_math.vpi", routines_of_va_math}, {"v2009.vpi", routines_of_v2009}, {"vhdl_sys.vpi", routines_of_vhdl_sys}, {"vhdl_textio.vpi", routines_of_vhdl_textio}, {"vvp.tgt", nullptr}, {"null.tgt", nullptr}};
}

void* ov_dlopen(const char* name, int) {
    const char* slash = std::strrchr(name, '/');
    for (const Library& l : all) if (!std::strcmp(l.file, slash ? slash + 1 : name)) return (void*)&l;
    return nullptr;
}
void* ov_dlsym(void* library, const char* name) {
    if (!std::strcmp(name, "vlog_startup_routines")) return (void*)static_cast<const Library*>(library)->routines;
#ifdef COMPILER
    if (!std::strcmp(name, "target_design")) return std::strcmp(static_cast<const Library*>(library)->file, "null.tgt") ? (void*)target_design : (void*)looked_through;
    if (!std::strcmp(name, "target_query")) return (void*)target_query;
#endif
    return nullptr;
}
}
