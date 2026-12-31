# KLayout without its window, as WebAssembly: what runs a process's DRC and LVS decks in a browser. Built from KLayout's own source (KLAYOUT_DIR), unchanged,
# and a Ruby built for WebAssembly (build.sh), the decks' language. GPL version 3: a program of its own beside the engine, not a part of it (docs/web.md).
cmake_minimum_required(VERSION 3.21)
project(klayout_wasm CXX C)
set(KLAYOUT_DIR "" CACHE PATH "KLayout's source")
set(RUBY_SOURCE "" CACHE PATH "Ruby's source")
set(RUBY_BUILD "" CACHE PATH "and where build.sh built it")
set(K "${KLAYOUT_DIR}/src")
set(CMAKE_CXX_STANDARD 17)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_compile_options("-ffile-prefix-map=${KLAYOUT_DIR}=klayout" "-ffile-prefix-map=${RUBY_SOURCE}=ruby" "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=web/klayout")  # what a message says of a file, without whose computer it was built on

set(dirs tl gsi db rdb lym lib drc lvs pex)
foreach(d ${dirs})
    file(GLOB one "${K}/${d}/${d}/*.cc")
    list(APPEND sources ${one})
endforeach()
# what only the window, a network or git needs
set_source_files_properties("${K}/tl/tl/tlTimer.cc" PROPERTIES COMPILE_DEFINITIONS __linux__)  # reads /proc for its memory, which is not there: it reports none
set_source_files_properties("${K}/buddies/src/bd/strmrun.cc" PROPERTIES COMPILE_DEFINITIONS _force_link_target=_strmrun_link_target)  # defined in a header, once a library: here all are one
list(FILTER sources EXCLUDE REGEX "Qt\\.cc$|HttpStreamCurl|WebDAV|tlGit|tlFileSystemWatcher")
file(GLOB_RECURSE plugins "${K}/plugins/streamers/*/db_plugin/*.cc" "${K}/plugins/tools/net_tracer/db_plugin/*.cc")
list(FILTER plugins INCLUDE REGEX "/streamers/(common|gds2|oasis|lefdef)/")  # the layouts a deck is given, and the routed ones of the digital flow
file(GLOB stubs "${K}/pyastub/*.cc")
if(RUBY_BUILD)
    file(GLOB ruby "${K}/rba/rba/*.cc")
else()
    file(GLOB ruby "${K}/rbastub/*.cc")
endif()
# the decks' language itself is Ruby code in KLayout's resources
foreach(r drc/drc/drcResources lvs/lvs/lvsResources)
    get_filename_component(name ${r} NAME)
    add_custom_command(OUTPUT ${name}.cc COMMAND ${Python3_EXECUTABLE} "${K}/../scripts/pyqrc.py" "${K}/${r}.qrc" -o ${CMAKE_CURRENT_BINARY_DIR}/${name}.cc DEPENDS "${K}/${r}.qrc")
    list(APPEND resources ${CMAKE_CURRENT_BINARY_DIR}/${name}.cc)
endforeach()

add_library(klayout_core OBJECT ${sources} ${plugins} ${stubs} ${ruby} ${resources} "${K}/buddies/src/bd/strmrun.cc" "${K}/buddies/src/bd/bdInit.cc")
target_include_directories(klayout_core PRIVATE ${K}/tl/tl ${K}/gsi/gsi ${K}/db/db ${K}/rdb/rdb ${K}/lym/lym ${K}/lib/lib ${K}/drc/drc ${K}/lvs/lvs ${K}/pex/pex ${K}/rba/rba ${K}/pyastub ${K}/version ${K}/plugins/common ${K}/plugins/streamers/common ${K}/buddies/src/bd)
file(GLOB plugin_dirs "${K}/plugins/streamers/*/db_plugin")
target_include_directories(klayout_core PRIVATE ${plugin_dirs})
target_compile_definitions(klayout_core PRIVATE HAVE_EXPAT)
target_include_directories(klayout_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(klayout_core PRIVATE -Os -sUSE_ZLIB=1 -Wno-everything -fwasm-exceptions)
if(RUBY_BUILD)
    file(GLOB ruby_arch "${RUBY_BUILD}/.ext/include/*")
    set(ruby_src "${RUBY_SOURCE}")
    target_include_directories(klayout_core PRIVATE ${ruby_arch} ${ruby_src}/include)
    target_compile_definitions(klayout_core PRIVATE HAVE_RUBY HAVE_RUBY_VERSION_CODE=30408)
    # the extensions and library files a deck requires
    file(GLOB ruby_ext "${ruby_src}/ext/date/*.c" "${ruby_src}/ext/pathname/*.c" "${ruby_src}/ext/monitor/*.c" "${ruby_src}/ext/json/generator/generator.c" "${ruby_src}/ext/json/parser/parser.c" "${ruby_src}/enc/encdb.c")
    set_source_files_properties("${ruby_src}/ext/json/generator/generator.c" PROPERTIES COMPILE_DEFINITIONS JSON_GENERATOR)
    set(lib "${CMAKE_CURRENT_BINARY_DIR}/ruby-lib")
    file(COPY "${ruby_src}/lib/logger.rb" "${ruby_src}/lib/logger" "${ruby_src}/lib/time.rb" "${ruby_src}/lib/set.rb" "${ruby_src}/lib/set" "${ruby_src}/ext/date/lib/date.rb" "${ruby_src}/ext/pathname/lib/pathname.rb" "${ruby_src}/ext/monitor/lib/monitor.rb" "${ruby_src}/ext/json/lib/json.rb" "${ruby_src}/ext/json/lib/json" DESTINATION "${lib}" FILES_MATCHING PATTERN "*.rb")
    file(WRITE "${lib}/etc.rb" "module Etc; def self.nprocessors = 1; end  # of the extension, what a deck asks\n")
    file(WRITE "${lib}/rbconfig.rb" "module RbConfig; CONFIG = {'host_os' => 'emscripten', 'EXEEXT' => ''}; end\n")
    add_executable(klayout "${K}/buddies/src/bd/main.cc" stubs.c xml.cpp ${ruby_ext} $<TARGET_OBJECTS:klayout_core>)
    target_compile_options(klayout PRIVATE -Os -fwasm-exceptions -Wno-everything)
    target_compile_definitions(klayout PRIVATE BD_TARGET=strmrun HAVE_RUBY HAVE_STRNLEN HAVE_RB_HASH_BULK_INSERT HAVE_RB_HASH_NEW_CAPA HAVE_RB_ENC_INTERNED_STR)  # what Ruby 3.4 has, for json
    target_include_directories(klayout PRIVATE ${RUBY_BUILD} ${ruby_arch} ${ruby_src}/include ${ruby_src} ${K}/tl/tl ${K}/gsi/gsi ${K}/db/db ${K}/rba/rba ${K}/pyastub ${K}/version ${K}/buddies/src/bd)
    target_link_libraries(klayout PRIVATE ${RUBY_BUILD}/libruby-static.a)
    target_link_options(klayout PRIVATE -fwasm-exceptions -sUSE_ZLIB=1 -sMODULARIZE=1 -sEXPORT_NAME=createKLayout -sENVIRONMENT=worker,node -sFORCE_FILESYSTEM=1 -lproxyfs.js -sEXPORTED_RUNTIME_METHODS=FS,PROXYFS,callMain
        -sINVOKE_RUN=0 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sINITIAL_MEMORY=64MB -sSTACK_SIZE=8MB -O1 -Wl,--wrap=ruby_init,--wrap=_ZN2tl7JobBaseC2Ei,--wrap=_ZN2tl7JobBase15set_num_workersEi "SHELL:--embed-file ${lib}@/ruby/lib/ruby/3.4.0" "SHELL:--embed-file ${CMAKE_CURRENT_SOURCE_DIR}/run.rb@/run.rb")
    # Optimized here and not by the linker: the start-up code, joined into one function, is more than a browser takes
    add_custom_command(TARGET klayout POST_BUILD COMMAND ${EMSCRIPTEN_ROOT_PATH}/../bin/wasm-opt -O1 --one-caller-inline-max-function-size=2000 --all-features klayout.wasm -o small.wasm)  # -Os and -Oz take ten times as long for nothing off the download
endif()
