#!/bin/sh
# Beside the programs of a folder, and of the folders in it, each library of MSYS2's they load: sh libraries.sh <folder>
set -eu
find "$1" \( -name '*.exe' -o -name '*.dll' -o -name '*.pyd' \) -print0 | xargs -0 ldd 2>/dev/null | awk '$3 ~ /^\/ucrt64\// {print $3}' | sort -u | while read -r f; do [ -f "$1/$(basename "$f")" ] || cp "$f" "$1/"; done
