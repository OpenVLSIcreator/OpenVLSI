# openvlsi_core.wasm (docs/web.md): the command registry, the design database and TreeSPICE in one module, for a page's worker or node
add_library(treespice_call OBJECT ${CMAKE_SOURCE_DIR}/acutesim_engine/cli/engine_cli_main.cpp)
target_compile_definitions(treespice_call PRIVATE main=treespice_main)
target_link_libraries(treespice_call PUBLIC acutesim_engine)

set(CMAKE_AUTOMOC ON)
add_executable(openvlsi_core bridge.cpp qt_calls.cpp ${CMAKE_SOURCE_DIR}/app/session.cpp ${CMAKE_SOURCE_DIR}/app/session.h ${CMAKE_SOURCE_DIR}/app/scene.cpp)
target_link_libraries(openvlsi_core PRIVATE openvlsi_cmd treespice_call)
target_link_options(openvlsi_core PRIVATE
    -lembind -sMODULARIZE=1 -sEXPORT_NAME=createOpenVLSI -sENVIRONMENT=web,worker,node -sFORCE_FILESYSTEM=1
    -sEXPORTED_RUNTIME_METHODS=FS,ccall,UTF8ToString,HEAPF32 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sINITIAL_MEMORY=64MB -sSTACK_SIZE=8MB
    -sDEFAULT_PTHREAD_STACK_SIZE=4MB -sPTHREAD_POOL_SIZE=12 -sPTHREAD_POOL_SIZE_STRICT=2 -sEXIT_RUNTIME=0 --no-entry)
