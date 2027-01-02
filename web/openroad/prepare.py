#!/usr/bin/env python3
"""A copy of OpenROAD's source with the parts a page is built of: python3 prepare.py <OpenROAD> <copy> [<folder>]. The source itself is not touched, which its own
build would. With a folder, the build for Windows (packaging/windows/openroad): the same parts, its CMakeLists.txt and src.cmake in place of the page's, and threads."""
import re
import subprocess
import sys
from pathlib import Path

source, copy = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
here = Path(__file__).resolve().parent
build = Path(sys.argv[3]).resolve() if len(sys.argv) > 3 else here
page = build == here
KEPT = "ant cts dbSta dpl drt dst est fin grt gpl gui ifp odb pad pdn ppl psm rcx rsz sta stt tap upf utl web cmake".split()
LEFT_OUT = "cgt cut dft exa mpl par ram rmp syn web wmk".split()  # what needs OR-Tools or ABC, a server, or is not on the way from a netlist to its layout (of web, what the others draw with stays)

(copy / "src").mkdir(parents=True, exist_ok=True)
sync = ["rsync", "-a", "--delete", "--exclude=test/", "--exclude=tests/", "--exclude=.git", "--exclude=CMakeLists.txt", *[f"--exclude={f}" for f in ("dbITerm.h", "dbBTerm.h", "dbModITerm.h", "dbCore.h", "mbff.cpp", "messages.cmake", "TritonRoute.cpp")], "--exclude=doc/", "--exclude=/sta/examples/"]
subprocess.run([*sync, *[str(source / "src" / m) for m in KEPT], str(copy / "src")], check=True)
for d in ("include", "etc", "third-party/gif-h", "third-party/lodepng"):
    (copy / d).mkdir(parents=True, exist_ok=True)
    (copy / d).parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([*sync, str(source / d) + "/", str(copy / d)], check=True)


def write(path, text):
    """Only when it differs: what is unchanged is not built again"""
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


for m in KEPT:
    for f in (source / "src" / m).rglob("CMakeLists.txt"):
        if "test" not in f.parts:
            write(copy / f.relative_to(source), re.sub(r"^\s*add_subdirectory\(test\)\n", "", f.read_text(), flags=re.M))  # (its tests are not here)

# The application's own object, with the parts that are here
text = (source / "src/OpenRoad.cc").read_text()
members = {"cgt": "clock_gating_", "dft": "dft_", "exa": "example_", "mpl": "macro_placer_", "par": "partitionMgr_", "ram": "ram_gen_", "rmp": "restructure_", "syn": "synthesis_", "web": "web_server_", "wmk": "watermark_"}
for m in LEFT_OUT:
    text = re.sub(rf'^#include "{m}/[^\n]*\n', "", text, flags=re.M)
    text = re.sub(rf"^  {m}::init[^;]*;\n", "", text, flags=re.M)
    if m in members:
        text = re.sub(rf"^  delete {members[m]};\n", "", text, flags=re.M)
        text = re.sub(rf"^  {members[m]}\s*= new {m}::[^;]*;\n", "", text, flags=re.M)
text, n = re.subn(r"  if \(web_server_[^{]*\{[^}]*\}\n", "", text)
if page:
    text, k = re.subn(r"sta_->setThreadCount\(threads_\)", "sta_->setThreadCount(1)", text)  # the page's threads are the router's (omp.cpp)
    assert k == 1
write(copy / "src/OpenRoad.cc", text)
write(copy / "src/Design.cc", (source / "src/Design.cc").read_text().replace('#include "wmk/Watermark.h"\n', ""))
for f in ("Tech.cc", "Design.i", "options.i", "OpenRoad.i", "OpenRoad.tcl", "Metrics.tcl", "Exception.i"):
    write(copy / "src" / f, (source / "src" / f).read_text())
web = copy / "src/web/CMakeLists.txt"
write(web, web.read_text().split("swig_lib(")[0])  # gui_core alone
(copy / "src/sta/doc").mkdir(exist_ok=True)  # where its build writes
sta = copy / "src/sta/CMakeLists.txt"
write(sta, sta.read_text().replace("if(ipo_supported)", "if(FALSE)"))  # one part joined at link time and the rest not is slow for nothing
write(copy / "src/cmake/messages.cmake", "function(messages)\nendfunction()\n")  # its check of the messages' numbers, which writes into the source
def edit(path, *changes):
    """Lines of its own that are others here; each has to be there, once"""
    new = (source / "src" / path).read_text()
    for old, now in changes:
        if new.count(old) != 1:
            sys.exit(f"{path} no longer has, once: {old}")
        new = new.replace(old, now)
    write(copy / "src" / path, new)


# A terminal's address keeps what kind it is in its lowest three bits (dbNetwork), which on 32 bits it has free only when told to: the classes, and the page they lie in
edit("odb/src/db/dbITerm.h", ("class _dbITerm : public", "class alignas(8) _dbITerm : public"))
edit("odb/src/db/dbBTerm.h", ("class _dbBTerm : public", "class alignas(8) _dbBTerm : public"))
edit("odb/src/db/dbModITerm.h", ("class _dbModITerm : public", "class alignas(8) _dbModITerm : public"))
edit("odb/src/db/dbCore.h", ("  uint32_t page_addr_;\n  uint32_t alloc_cnt_;\n", "  uint32_t page_addr_;\n  uint32_t alloc_cnt_;\n  uint32_t filler_;\n"))
# Its test that OpenMP gives it two threads: here there may be one (omp.cpp)
edit("drt/src/TritonRoute.cpp", *([("omp_get_num_threads() != 2", "false")] if page else []))
if not page:  # a folder and a file that Windows has under other names
    edit("utl/src/ScopedTemporaryFile.cpp", ('strncpy(path_, "/tmp/openroad_CFileUtilsTest_XXXXXX", sizeof(path_) - 1);', 'strncpy(path_, "openroad_XXXXXX", sizeof(path_) - 1);'))
    edit("utl/src/SuppressStdout.cpp", ('"/dev/null"', '"NUL"'))
    edit("utl/src/mem_stats.cpp", ("#include <psapi.h>\n#include <windows.h>\n", "#include <windows.h>\n\n#include <psapi.h>\n"))  # (the second needs the first)
write(copy / "src/gpl/src/mbff.cpp", (here / "stand-ins/mbff.cpp").read_text())
write(copy / "src/CMakeLists.txt", (build / "src.cmake").read_text())
write(copy / "CMakeLists.txt", (build / "CMakeLists.txt").read_text())
