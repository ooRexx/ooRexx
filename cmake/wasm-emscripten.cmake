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
         ${build_interpreter_dir}/platform/node/SystemCommandsNode.cpp
         ${build_rexxapi_common_dir}/platform/node/SysNodeConnection.cpp)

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
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/${build_extensions_rxregexp_dir}/rxregexp.cls@/rxregexp.cls")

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
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-pre.js"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/node/node-sockets-pre.js")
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
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/yaml/yaml.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/logicalwrapper/logicalwrapper.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/csvStream/csvStream.cls
    ${CMAKE_CURRENT_SOURCE_DIR}/extensions/dateparser/dateparser.cls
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
# --orx-wasm-TOOL, see utilities/rexx/platform/hosted/rexxc-main.cpp)
foreach (ORX_NODE_TOOL rexx rexxc rxqueue rxsubcom)
  if (ORX_NODE_TOOL STREQUAL "rexx")
    set(ORX_NODE_OPTION "")
  else ()
    set(ORX_NODE_OPTION "--orx-wasm-${ORX_NODE_TOOL} ")
  endif ()
  configure_file(platform/node/launcher.in ${CMAKE_BINARY_DIR}/node-launchers/${ORX_NODE_TOOL} @ONLY)
  file(COPY ${CMAKE_BINARY_DIR}/node-launchers/${ORX_NODE_TOOL} DESTINATION ${ORX_NODE_DIR}
       FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endforeach ()
