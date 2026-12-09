# The Emscripten build (Node and the browsers): what the Emscripten
# runtime adds to librexx, and the compile and link options of its
# libraries and executables.  Included by CMakeLists.txt once those
# targets are defined.

# what the Emscripten runtime gives its hosts, and what Node gives
target_include_directories(rexx PRIVATE common/platform/emscripten)

# The Emscripten runtime and its hosts: what they answer the hosted layer
# (weak symbols there, so these objects must be linked in whole: the
# executables take librexx with WHOLE_ARCHIVE)
target_sources(rexx PRIVATE ${build_common_dir}/platform/emscripten/SysProcessEmscripten.cpp)
target_sources(rexx PRIVATE ${build_interpreter_dir}/platform/emscripten/TimeSupportEmscripten.cpp
         ${build_interpreter_dir}/platform/emscripten/NativeStackEmscripten.cpp)

# native WebAssembly exceptions, the standardized ones (exnref): the legacy
# encoding is deprecated (Firefox warns).  WebKit's wasm interpreter before
# 26.6 does not catch an exception thrown by a call_indirect that ends a
# try body (either encoding); with exnref the compiler produces that shape
# far less often (4 sites instead of 52), so a Rexx error raised in cold
# code, e.g. on a new thread, no longer kills the run there.
# Needs Chrome 137, Firefox 131, Safari 18.4, Node 22.
# Every object with exceptions must use the same encoding (wasm/build-web.sh
# compiles web-jdor.cpp with it too): Chromium rejects a module that mixes.
set(ORX_WASM_EH -fwasm-exceptions -sWASM_LEGACY_EXCEPTIONS=0)
target_compile_options(rexx PRIVATE -pthread ${ORX_WASM_EH})
target_compile_options(rexxapi PRIVATE -pthread ${ORX_WASM_EH})

target_compile_options(rexximage PRIVATE -pthread ${ORX_WASM_EH})
target_link_options(rexximage PRIVATE
    -pthread ${ORX_WASM_EH}
    -sNODERAWFS=1
    # passwd entry of the current user (see SysProcess.cpp)
    -Wl,--wrap=getpwnam,--wrap=getpwuid
    -sEXIT_RUNTIME=1
    -sSTACK_SIZE=8388608
    -sINITIAL_MEMORY=67108864
    -sALLOW_MEMORY_GROWTH=1)

# The normal runtime uses MEMFS and carries its image with it.  The
# interpreter runs on a pthread (PROXY_TO_PTHREAD) so the JS main thread
# stays free to start workers and deliver WebSocket events; blocking is
# legal on the worker, so Asyncify is not needed.
add_dependencies(rexx_exe rexx_img)
target_compile_options(rexx_exe PRIVATE -pthread ${ORX_WASM_EH})
target_link_options(rexx_exe PRIVATE
    -pthread ${ORX_WASM_EH}
    -sPROXY_TO_PTHREAD=1
    # passwd entry of the current user (see SysProcess.cpp)
    -Wl,--wrap=getpwnam,--wrap=getpwuid
    # pre-start workers: the proxied main thread takes one, the rest make
    # the first START/REPLY/.Alarm threads start in ~1 ms instead of ~50 ms
    # (each new worker loads the whole module); timing-sensitive tests
    # (GUARD, TRACE of REPLY) depend on it
    -sPTHREAD_POOL_SIZE=4
    -sFORCE_FILESYSTEM=1
    -sEXIT_RUNTIME=1
    -sSTACK_SIZE=8388608
    -sINITIAL_MEMORY=67108864
    -sALLOW_MEMORY_GROWTH=1
    -sENVIRONMENT=node,web,worker
    "SHELL:--preload-file ${ORX_IMAGE_OUTPUT_LOCATION}/rexx.img@/rexx.img"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxsock_dir}/socket.cls@/socket.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxsock_dir}/streamsocket.cls@/streamsocket.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxregexp_dir}/rxregexp.cls@/rxregexp.cls")

# rxsock's code for Emscripten's sockets, when rxsock is in librexx
if (ORX_WASM_SYSTEM_PACKAGES)
  target_sources(rexx PRIVATE ${build_extensions_rxsock_dir}/platform/emscripten/RxSockEmscripten.cpp)
endif ()
