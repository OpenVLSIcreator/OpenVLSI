#!/usr/bin/env python3
"""Magic's source where it takes a path to be Unix's, for Windows' too: python3 paths.py <copy of magic>. C:/a is a path from the root, its colon ends no entry of a search
path, and a pointer is as long as it is there (posix/posix.h has rooted and endsEntry). Each place has to be there as often as it says: another version is looked at anew."""
import sys
from pathlib import Path

source = Path(sys.argv[1])


def edit(name, *changes):
    path = source / name
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    if changes[0][1] in text:
        return  # done already
    for old, new, times in changes:
        if text.count(old) != times:
            sys.exit(f"{name} has {text.count(old)} times, and not {times}: {old}")
        text = text.replace(old, new)
    path.write_text(text, encoding="utf-8", errors="surrogateescape", newline="\n")


edit("utils/magic.h", ("#if SIZEOF_VOID_P == SIZEOF_UNSIGNED_LONG\n", "#ifdef _WIN64\ntypedef uintptr_t pointertype;\ntypedef intptr_t spointertype;\n#elif SIZEOF_VOID_P == SIZEOF_UNSIGNED_LONG\n", 1))
edit("utils/path.c",
     ("if (file[0] == '/'\n", "if (rooted(file)\n", 3), ("|| (file[0] == '/'))", "|| rooted(file))", 2),
     ("while ((*ps != '\\0') && !isspace(*ps) && (*ps != ':'))\n\tif (size > 0)", "while ((*ps != '\\0') && !isspace(*ps) && !endsEntry(ps, *psource))\n\tif (size > 0)", 1),
     ("if ((*pOld != '/') && (*pOld != '~')", "if (!rooted(pOld) && (*pOld != '~')", 1),
     ("\twhile ((!isspace(*pOld)) && (*pOld != ':') && (*pOld != 0))\n", "\tconst char *pEntry = pOld;\n\twhile ((!isspace(*pOld)) && !endsEntry(pOld, pEntry) && (*pOld != 0))\n", 1))
edit("database/DBio.c",
     ("    if (*path != '/')\n", "    if (!rooted(path))\n", 1), ("    if (*dir == '/') return StrDup", "    if (rooted(dir)) return StrDup", 1),
     ("(file == NULL) || (*file == '/') ||", "(file == NULL) || rooted(file) ||", 1), ("((*pathptr != '/') && (*pathptr != '~'))", "(!rooted(pathptr) && (*pathptr != '~'))", 1),
     ("(cellDef->cd_file != NULL) && (cellDef->cd_file[0] == '/')", "(cellDef->cd_file != NULL) && rooted(cellDef->cd_file)", 1))
edit("calma/CalmaWrite.c", ("(fi == NULL) && (*filename != '/') &&", "(fi == NULL) && !rooted(filename) &&", 1))
edit("debug/debugFlags.c", ("(unsigned long)clientID", "(unsigned long)(pointertype)clientID", 1))
edit("plot/plotInt.h", ("!defined(CYGWIN) &&", "!defined(CYGWIN) && !defined(_WIN32) &&", 1))  # (which lacks vfont.h too)
