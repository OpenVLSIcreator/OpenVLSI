# openvlsi_core.wasm (docs/web.md): the command registry, the design database and TreeSPICE in one module, for a page's worker or node
add_library(treespice_call OBJECT ${CMAKE_SOURCE_DIR}/acutesim_engine/cli/engine_cli_main.cpp)
target_compile_definitions(treespice_call PRIVATE main=treespice_main)
target_link_libraries(treespice_call PUBLIC acutesim_engine)

set(CMAKE_AUTOMOC ON)
add_executable(openvlsi_core ../futex.cpp threads.cpp bridge.cpp window.cpp qt_calls.cpp ${CMAKE_SOURCE_DIR}/app/lessons.cpp ${CMAKE_SOURCE_DIR}/app/lessons.h ${CMAKE_SOURCE_DIR}/app/session.cpp ${CMAKE_SOURCE_DIR}/app/session.h ${CMAKE_SOURCE_DIR}/app/scene.cpp)
target_link_libraries(openvlsi_core PRIVATE openvlsi_cmd treespice_call)
file(GLOB lessons CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/lessons/*.json)
qt_add_resources(openvlsi_core "lessons" PREFIX "/lessons" BASE "${CMAKE_SOURCE_DIR}/lessons" FILES ${lessons})
# The processes' transistor models, compiled from Verilog-A for this module (web/core/models/build.sh). Without them ideal parts simulate, and a kit's do not
set(OPENVLSI_WEB_MODELS "${CMAKE_BINARY_DIR}/models" CACHE PATH "what web/core/models/build.sh made")
if(EXISTS "${OPENVLSI_WEB_MODELS}/models.cpp")
    file(GLOB model_objects CONFIGURE_DEPENDS "${OPENVLSI_WEB_MODELS}/*.o")
    set_source_files_properties(${model_objects} PROPERTIES EXTERNAL_OBJECT ON)
    target_sources(openvlsi_core PRIVATE "${OPENVLSI_WEB_MODELS}/models.cpp" ${model_objects})
    target_compile_definitions(openvlsi_core PRIVATE OPENVLSI_WEB_MODELS)
    target_compile_definitions(acutesim_engine_objects PRIVATE dlopen=ov_dlopen dlsym=ov_dlsym dlclose=ov_dlclose dlerror=ov_dlerror)  # TreeSPICE's loader finds them there
else()
    message(WARNING "no compiled transistor models (web/core/models/build.sh)")
endif()
target_link_options(openvlsi_core PRIVATE
    -lembind -sMODULARIZE=1 -sEXPORT_NAME=createOpenVLSI -sENVIRONMENT=web,worker,node -sFORCE_FILESYSTEM=1 -sMALLOC=mimalloc
    -sEXPORTED_RUNTIME_METHODS=wasmMemory,FS,ccall,UTF8ToString,HEAPF32,stringToNewUTF8 -sEXPORTED_FUNCTIONS=_malloc,_free -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sINITIAL_MEMORY=64MB -sSTACK_SIZE=8MB
    -sDEFAULT_PTHREAD_STACK_SIZE=4MB -sPTHREAD_POOL_SIZE=24 -sPTHREAD_POOL_SIZE_STRICT=2 -sEXIT_RUNTIME=0 --no-entry -Wl,--wrap=emscripten_futex_wait -Wl,--wrap=emscripten_num_logical_cores
    -Wl,--wrap=pthread_create -Wl,--wrap=pthread_join -Wl,--wrap=pthread_detach)
# What is downloaded before the page starts: commands, forms and records are built for size; the simulator, its models and the geometry for speed
foreach(t openvlsi_cmd openvlsi_flow openvlsi_sim openvlsi_sch openvlsi_kit oadb openvlsi_core treespice_call)
    target_compile_options(${t} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Os>)
endforeach()
