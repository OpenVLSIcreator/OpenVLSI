#!/bin/sh
# Icarus Verilog as WebAssembly, for testbenches in the browser: its driver, preprocessor, compiler and simulator, each a small program of its own, into
# web/engine. Needs its source (version 12) and the Emscripten of web/core/build.sh (EMSDK_ENV). A minute.
#   ICARUS_DIR=/path/to/iverilog-12_0 sh web/icarus/build.sh
set -eu
: "${ICARUS_DIR:?Icarus Verilog\'s source, github.com/steveicarus/iverilog, tag v12_0}"
cd "$(dirname "$0")/../.."
. "${EMSDK_ENV:-$HOME/Qt/emsdk/emsdk_env.sh}" >/dev/null 2>&1
src=$(cd "$ICARUS_DIR" && pwd); gen=$PWD/build-icarus/gen
mkdir -p "$gen/ivl" "$gen/vvp" "$gen/vpi" "$gen/ivlpp" "$gen/driver" "$gen/tgt"
if [ ! -f "$gen/done" ]; then
  # What configure would find out: a page has the C library's everything but shared libraries, readline and compression
  has='HAVE_IOSFWD HAVE_GETOPT_H HAVE_INTTYPES_H HAVE_DLFCN_H HAVE_FCHMOD HAVE_LROUND HAVE_LLROUND HAVE_NAN HAVE_SYS_WAIT_H HAVE_ALLOCA_H HAVE_FSEEKO HAVE_REALPATH HAVE_FMIN HAVE_FMAX HAVE_STDINT_H HAVE_LIBZ _LARGEFILE_SOURCE'
  configured() {
    cp "$src/$1" "$2"
    for h in $has; do sed -i.was -E "s/^# undef $h\$/# define $h 1/" "$2"; done
    sed -i.was -E 's/(SIZEOF_UNSIGNED_LONG_LONG) 0/\1 8/; s/(SIZEOF_UNSIGNED_LONG|SIZEOF_UNSIGNED|SIZEOF_VOID_P) 0/\1 4/' "$2"; rm "$2.was"
  }
  configured config.h.in "$gen/ivl/config.h"; configured _pli_types.h.in "$gen/_pli_types.h"; configured vvp/config.h.in "$gen/vvp/config.h"
  configured vpi/vpi_config.h.in "$gen/vpi/vpi_config.h"; configured tgt-vvp/vvp_config.h.in "$gen/tgt/vvp_config.h"
  echo '#define VERSION_TAG ""' > "$gen/version_tag.h"
  # The parsers and lexers, as its makefiles make them
  (cd "$gen/ivl" && bison -t -p VL --defines=parse.h -o parse.cc "$src/parse.y"; bison -t -p syn_ -o syn-rules.cc "$src/syn-rules.y"; flex -s -t "$src/lexor.lex" > lexor.cc
    gperf -o -i 7 -C -k '1-4,6,9,$' -H keyword_hash -N check_identifier -t "$src/lexor_keyword.gperf" > lexor_keyword.cc)
  (cd "$gen/vvp" && bison -t --defines=parse.h -o parse.cc "$src/vvp/parse.y"; flex -s -olexor.cc "$src/vvp/lexor.lex"; cc -w -o draw_tt "$src/vvp/draw_tt.c"; ./draw_tt > tables.cc)
  (cd "$gen/vpi" && for f in sys_readmem_lex sdf_lexor table_mod_lexor; do flex -t "$src/vpi/$f.lex" > $f.c; done
    bison -t -p sdf -d -o sdf_parse.c "$src/vpi/sdf_parse.y"; bison -t -p tblmod -d -o table_mod_parse.c "$src/vpi/table_mod_parse.y")
  (cd "$gen/ivlpp" && flex -t "$src/ivlpp/lexor.lex" > lexor.c); (cd "$gen/driver" && flex -s -t "$src/driver/cflexor.lex" > cflexor.c; bison -t -p cf -d -o cfparse.c "$src/driver/cfparse.y")
  # the one line of its own that is another here: the scheduler asks whether to stop
  awk '{ print } /if \(schedule_runnable\) while \(sched_list\) \{/ { print "\t    if (ov_stopped()) { fprintf(stderr, \"the simulation was stopped\\n\"); schedule_finish(1); }" }' "$src/vvp/schedule.cc" > "$gen/vvp/schedule.cc"; grep -q ov_stopped "$gen/vvp/schedule.cc"
  touch "$gen/done"
fi 2>"$gen/log" || { cat "$gen/log"; exit 1; }
emcmake cmake -G Ninja -S web/icarus -B build-icarus -DCMAKE_BUILD_TYPE=Release -DICARUS_DIR="$src" -DGEN="$gen" >/dev/null
cmake --build build-icarus -j"${JOBS:-8}"
mkdir -p web/engine/icarus
for p in iverilog ivlpp ivl vvp; do cp build-icarus/$p.js build-icarus/$p.wasm web/engine/icarus/; done
cp web/icarus/icarus.js "$src/constants.vams" "$src/disciplines.vams" web/engine/icarus/
