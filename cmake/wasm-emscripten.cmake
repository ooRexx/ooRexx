# The Emscripten build (Node and the browsers): what the Emscripten
# runtime adds to librexx, and the compile and link options of its
# libraries and executables.  Included by CMakeLists.txt once those
# targets are defined.

# what the Emscripten runtime gives its hosts, and what Node gives
target_include_directories(rexx PRIVATE common/platform/emscripten common/platform/node rexxapi/common/platform/node)

# The Emscripten runtime and its hosts: what they answer the hosted layer
# (weak symbols there, so these objects must be linked in whole: the
# executables take librexx with WHOLE_ARCHIVE)
target_sources(rexx PRIVATE ${build_common_dir}/platform/emscripten/SysProcessEmscripten.cpp
         ${build_common_dir}/platform/node/SysProcessNode.cpp)
target_sources(rexx PRIVATE ${build_interpreter_dir}/platform/emscripten/TimeSupportEmscripten.cpp
         ${build_interpreter_dir}/platform/emscripten/NativeStackEmscripten.cpp
         ${build_interpreter_dir}/platform/node/SysFileSystemNode.cpp
         ${build_interpreter_dir}/platform/node/SysRexxUtilNode.cpp
         ${build_interpreter_dir}/platform/node/SystemCommandsNode.cpp
         ${build_rexxapi_common_dir}/platform/node/SysNodeConnection.cpp)

# native WebAssembly exceptions, the standardized ones (exnref): the legacy
# encoding is deprecated (Firefox warns).  WebKit's wasm interpreter before
# 26.6 does not catch an exception thrown by a call_indirect that ends a
# try body (either encoding); with exnref the compiler produces that shape
# far less often (4 sites instead of 52), so a Rexx error raised in cold
# code, e.g. on a new thread, no longer kills the run there.
# Needs Chrome 137, Firefox 131, Safari 18.4, Node 22.
# Every object with exceptions must use the same encoding (the targets
# rexx_node and rexx_web compile their extra sources with it too): Chromium
# rejects a module that mixes.
set(ORX_WASM_EH -fwasm-exceptions -sWASM_LEGACY_EXCEPTIONS=0)
target_compile_options(rexx PRIVATE -pthread ${ORX_WASM_EH})
# SysNodeConnection.cpp (platform/node) is also the daemon: the server
target_include_directories(rexx PRIVATE ${build_rexxapi_server_dir})
target_compile_options(rexxapi PRIVATE -pthread ${ORX_WASM_EH})

target_compile_options(rexximage PRIVATE -pthread ${ORX_WASM_EH})
target_link_options(rexximage PRIVATE
    -pthread ${ORX_WASM_EH}
    -sNODERAWFS=1
    # passwd entry of the current user (see SysProcess.cpp)
    -Wl,--wrap=getpwnam,--wrap=getpwuid
    # rxsock (whole-archive librexx) imports orxNodeResolve
    "SHELL:--js-library ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/platform/emscripten/node-resolve.js"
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
    # rxsock (whole-archive librexx) imports orxNodeResolve
    "SHELL:--js-library ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/platform/emscripten/node-resolve.js"
    -sFORCE_FILESYSTEM=1
    -sEXIT_RUNTIME=1
    -sSTACK_SIZE=8388608
    -sINITIAL_MEMORY=67108864
    -sALLOW_MEMORY_GROWTH=1
    -sENVIRONMENT=node,web,worker
    "SHELL:--preload-file ${ORX_IMAGE_OUTPUT_LOCATION}/rexx.img@/rexx.img"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxsock_dir}/socket.cls@/socket.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxsock_dir}/streamsocket.cls@/streamsocket.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxregexp_dir}/rxregexp.cls@/rxregexp.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/platform/wasm/rxwasmsys/wasmsystem.cls@/wasmsystem.cls")

# rxsock's code for Emscripten's sockets, when rxsock is in librexx
if (ORX_WASM_SYSTEM_PACKAGES)
  target_sources(rexx PRIVATE ${build_extensions_rxsock_dir}/platform/emscripten/RxSockEmscripten.cpp)
endif ()

# The Node command line (bin-node): rexx, and the tools of the same
# rexx.js, that see the host's files (NODERAWFS), environment and processes
# (common/platform/node/node-pre.js), next to the classes, rexxtry and the
# Rexx Parser's utilities, as a native installation has them.  rexx_exe
# linked again, without its file system image: its sources, libraries and
# options, the same objects.
set(ORX_NODE_DIR ${CMAKE_BINARY_DIR}/bin-node)
get_target_property(orx_node_sources rexx_exe SOURCES)
add_executable(rexx_node ${orx_node_sources})
set_target_properties(rexx_node PROPERTIES OUTPUT_NAME rexx RUNTIME_OUTPUT_DIRECTORY ${ORX_NODE_DIR})
foreach (orx_property INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS LINK_LIBRARIES)
  get_target_property(orx_value rexx_exe ${orx_property})
  if (orx_value)
    set_target_properties(rexx_node PROPERTIES ${orx_property} "${orx_value}")
  endif ()
endforeach ()
get_target_property(orx_node_link rexx_exe LINK_OPTIONS)
list(FILTER orx_node_link EXCLUDE REGEX "--preload-file|^-sENVIRONMENT=|^-sFORCE_FILESYSTEM=")
target_link_options(rexx_node PRIVATE ${orx_node_link} -sNODERAWFS=1 -sNODERAWSOCKETS=1 -sENVIRONMENT=node
    "SHELL:--js-library ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-times.js"
    "SHELL:--js-library ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-sharing.js"
    "SHELL:--js-library ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-streams.js"
    "SHELL:-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$orxNodeSharing,$orxNodeStreams"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-pre.js"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-sockets-pre.js")
set_property(TARGET rexx_node APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-times.js
    ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-sharing.js
    ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-streams.js)
add_dependencies(rexx_node rexx_img)
set(orx_node_files
    ${ORX_IMAGE_OUTPUT_LOCATION}/rexx.img
    # rexxtry, as native installs have it next to rexx (rexx rexxtry)
    ${CMAKE_CURRENT_SOURCE_DIR}/samples/rexxtry.rex
    # the portable extension classes (::REQUIRES finds them next to rexx.img
    # via PATH): not the Windows ones, not ncurses (no native library here)
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/socket.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/streamsocket.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/mime.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/smtp.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxftp/rxftp.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxregexp/rxregexp.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/json/json.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/checksum/checksum.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/yaml/yaml.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/logicalwrapper/logicalwrapper.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/csvStream/csvStream.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/dateparser/dateparser.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/platform/wasm/rxwasmsys/wasmsystem.cls
    # the Rexx Parser (parser.cls and its parser/ directory, below)
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/parser/parser.cls
    # and its utilities, as a native installation has them in its bin
    # directory
    ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/highlight.rex
    ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/rexxcheck.rex
    ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/fencedcode.rex)
add_custom_command(TARGET rexx_node POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy ${orx_node_files} ${ORX_NODE_DIR}
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${ORX_NODE_DIR}/parser
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/extensions/parser/parser ${ORX_NODE_DIR}/parser)
# the launchers: rexx, and the tools of the same rexx.js (rexx.js
# --orx-wasm-TOOL, see utilities/rexx/platform/hosted/rexxc-main.cpp); and
# for Windows (cmd.exe, PowerShell) TOOL.cmd: the classes via REXX_PATH, not
# PATH, where cmd.exe would take rexx.js for "rexx" (.JS is in PATHEXT);
# rexx.img is found next to rexx.js
foreach (ORX_NODE_TOOL rexx rexxc rxqueue rxsubcom)
  if (ORX_NODE_TOOL STREQUAL "rexx")
    set(ORX_NODE_OPTION "")
  else ()
    set(ORX_NODE_OPTION "--orx-wasm-${ORX_NODE_TOOL} ")
  endif ()
  configure_file(platform/node/launcher.in ${CMAKE_BINARY_DIR}/node-launchers/${ORX_NODE_TOOL} @ONLY)
  file(COPY ${CMAKE_BINARY_DIR}/node-launchers/${ORX_NODE_TOOL} DESTINATION ${ORX_NODE_DIR}
       FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
  configure_file(platform/node/launcher.cmd.in ${ORX_NODE_DIR}/${ORX_NODE_TOOL}.cmd @ONLY NEWLINE_STYLE CRLF)
endforeach ()

# The browser runtime (bin-web): rexx_exe linked again as a modular runtime
# (createOoRexx) meant to run inside a Web Worker
# (platform/browser/ooRexx-worker.js), with interactive standard input
# (common/platform/browser/web-stdin.cpp and web-pre.js) and every portable
# extension class preloaded into /usr/lib/ooRexx.  The page API,
# platform/browser/ooRexx.js, is copied next to it.
set(ORX_WEB_DIR ${CMAKE_BINARY_DIR}/bin-web)
# The most the memory may grow to.  Every run creates a shared
# WebAssembly.Memory, and WebKit charges its declared maximum, not its size,
# against a budget of the whole page process when the memory is created; on
# iOS that budget is about 6 GiB, so with Emscripten's default maximum (2 GiB)
# a page could make only a few runs before new ones failed with "RangeError:
# Out of memory" until the browser was restarted.  512 MiB is far more than
# the test suite needs, and lets many more runs coexist with memories not yet
# reclaimed.
set(ORX_WASM_WEB_MAX_MEMORY 536870912 CACHE STRING "The most the browser runtime's memory may grow to (bytes)")
get_target_property(orx_web_sources rexx_exe SOURCES)
add_executable(rexx_web ${orx_web_sources})
set_target_properties(rexx_web PROPERTIES OUTPUT_NAME rexx RUNTIME_OUTPUT_DIRECTORY ${ORX_WEB_DIR})
foreach (orx_property INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS LINK_LIBRARIES)
  get_target_property(orx_value rexx_exe ${orx_property})
  if (orx_value)
    set_target_properties(rexx_web PROPERTIES ${orx_property} "${orx_value}")
  endif ()
endforeach ()
get_target_property(orx_web_link rexx_exe LINK_OPTIONS)
list(FILTER orx_web_link EXCLUDE REGEX "--preload-file|^-sENVIRONMENT=")
# what the browser adds, linked whole after the libraries: the interactive
# standard input and the output marks (web-stdin.cpp, which wraps read() and
# write())
add_library(rexx_web_extra STATIC common/platform/browser/web-stdin.cpp)
target_include_directories(rexx_web_extra PRIVATE ${build_api_dir} ${build_api_platform_dir} ${CMAKE_BINARY_DIR})
target_compile_definitions(rexx_web_extra PRIVATE HAVE_CONFIG_H OPSYS_EMSCRIPTEN)
target_compile_options(rexx_web_extra PRIVATE -UNDEBUG -std=gnu++11 -pthread ${ORX_WASM_EH})
target_link_libraries(rexx_web "$<LINK_LIBRARY:WHOLE_ARCHIVE,rexx_web_extra>")
# Emscripten's default list of the Module properties a page may set, plus
# mainScriptUrlOrBlob: the pthreads must load rexx.js, not the worker script
# that hosts the runtime
set(orx_web_incoming "[ENVIRONMENT,arguments,canvas,dynamicLibraries,elementPointerLock,instantiateWasm,locateFile,monitorRunDependencies,noExitRuntime,noInitialRun,onAbort,onExit,onRuntimeInitialized,postRun,preInit,preRun,print,printErr,setStatus,statusMessage,stderr,stdin,stdout,thisProgram,wasm,websocket,mainScriptUrlOrBlob]")
set(orx_web_prejs ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/browser/web-pre.js)
target_link_options(rexx_web PRIVATE ${orx_web_link}
    -Wl,--wrap=read,--wrap=write
    -sMAXIMUM_MEMORY=${ORX_WASM_WEB_MAX_MEMORY}
    -sENVIRONMENT=web,worker -sMODULARIZE=1 -sEXPORT_NAME=createOoRexx
    "-sINCOMING_MODULE_JS_API=${orx_web_incoming}"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/browser/web-pre.js"
    # the image, the portable extension classes (not ncurses: no native
    # library here), the Rexx Parser and its utilities
    "SHELL:--preload-file ${ORX_IMAGE_OUTPUT_LOCATION}/rexx.img@/rexx.img"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/socket.cls@/usr/lib/ooRexx/socket.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/streamsocket.cls@/usr/lib/ooRexx/streamsocket.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/mime.cls@/usr/lib/ooRexx/mime.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxsock/smtp.cls@/usr/lib/ooRexx/smtp.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxftp/rxftp.cls@/usr/lib/ooRexx/rxftp.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/rxregexp/rxregexp.cls@/usr/lib/ooRexx/rxregexp.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/json/json.cls@/usr/lib/ooRexx/json.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/checksum/checksum.cls@/usr/lib/ooRexx/checksum.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/yaml/yaml.cls@/usr/lib/ooRexx/yaml.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/logicalwrapper/logicalwrapper.cls@/usr/lib/ooRexx/logicalwrapper.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/csvStream/csvStream.cls@/usr/lib/ooRexx/csvStream.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/dateparser/dateparser.cls@/usr/lib/ooRexx/dateparser.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/platform/wasm/rxwasmsys/wasmsystem.cls@/usr/lib/ooRexx/wasmsystem.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/parser/parser.cls@/usr/lib/ooRexx/parser.cls"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/extensions/parser/parser@/usr/lib/ooRexx/parser"
    "SHELL:--preload-file ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/highlight.rex@/usr/lib/ooRexx/highlight.rex"
    "SHELL:--preload-file ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/rexxcheck.rex@/usr/lib/ooRexx/rexxcheck.rex"
    "SHELL:--preload-file ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/fencedcode.rex@/usr/lib/ooRexx/fencedcode.rex")
set_property(TARGET rexx_web APPEND PROPERTY LINK_DEPENDS ${orx_web_prejs})
add_dependencies(rexx_web rexx_img)
add_custom_command(TARGET rexx_web POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_CURRENT_SOURCE_DIR}/platform/browser/ooRexx.js
        ${CMAKE_CURRENT_SOURCE_DIR}/platform/browser/ooRexx-worker.js
        ${ORX_WEB_DIR})

# The test builds (bin-node-test, bin-web-test): rexx_node and rexx_web
# linked again with the test suite's native libraries (testbinaries/,
# platform/hosted/TestLibrariesHosted.cmake), for the API test groups of the
# test suite; the Node one also has the programs the suite runs as commands
# (rexxinstance, detach_root_terminate) as tools, with their launchers.  For
# testing only: built only when asked for (cmake --build BUILD --target
# rexx_node_test), and never installed.  Each starts as a copy of its
# runtime's directory, whose rexx.js and rexx.wasm it then replaces.
foreach (ORX_TEST_RUNTIME node web)
  set(orx_test_base rexx_${ORX_TEST_RUNTIME})
  set(orx_test_target ${orx_test_base}_test)
  set(orx_test_dir ${CMAKE_BINARY_DIR}/bin-${ORX_TEST_RUNTIME}-test)
  get_target_property(orx_test_sources ${orx_test_base} SOURCES)
  add_executable(${orx_test_target} EXCLUDE_FROM_ALL ${orx_test_sources})
  set_target_properties(${orx_test_target} PROPERTIES OUTPUT_NAME rexx RUNTIME_OUTPUT_DIRECTORY ${orx_test_dir})
  foreach (orx_property INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS LINK_LIBRARIES LINK_OPTIONS LINK_DEPENDS)
    get_target_property(orx_value ${orx_test_base} ${orx_property})
    if (orx_value)
      set_target_properties(${orx_test_target} PROPERTIES ${orx_property} "${orx_value}")
    endif ()
  endforeach ()
  target_link_libraries(${orx_test_target} "$<LINK_LIBRARY:WHOLE_ARCHIVE,orxtest_libraries>")
  add_dependencies(${orx_test_target} ${orx_test_base})
  add_custom_command(TARGET ${orx_test_target} PRE_LINK
      COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_BINARY_DIR}/bin-${ORX_TEST_RUNTIME} ${orx_test_dir})
endforeach ()
target_link_libraries(rexx_node_test "$<LINK_LIBRARY:WHOLE_ARCHIVE,orxtest_tools>")
# the launchers of the tools, written at configure time as rexx_node's are
# (the copy of bin-node keeps them)
foreach (ORX_NODE_TOOL rexxinstance detach_root_terminate)
  set(ORX_NODE_OPTION "--orx-wasm-${ORX_NODE_TOOL} ")
  configure_file(platform/node/launcher.in ${CMAKE_BINARY_DIR}/bin-node-test/${ORX_NODE_TOOL} @ONLY
                 FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
  configure_file(platform/node/launcher.cmd.in ${CMAKE_BINARY_DIR}/bin-node-test/${ORX_NODE_TOOL}.cmd @ONLY NEWLINE_STYLE CRLF)
endforeach ()
