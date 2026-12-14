# The WASI build (wasm32-wasip1-threads, wasi-sdk: see wasi-sdk-p1-threads.cmake):
# the compile and link options of every target.  Included by CMakeLists.txt
# before the configuration checks, which must see them too (the headers of
# common/platform/wasi, the emulated libraries).  They go before the options
# given on the command line, so that a host's build can change them (a
# smaller stack, say: the last -z stack-size counts).
#
# A WASI build runs in any WASI runtime as it is; a runtime that gives more
# (commands, local time, file names of its own system) defines the weak
# functions of SysWasmHost.hpp and SysWasiCompat.cpp and links them in.

set(ORX_WASI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/wasi)

set(ORX_WASI_HOST_FLAGS "")
# The host the WASI build is made for, if any: its functions are linked in
# (CMakeLists.txt, after the targets).  java: the JVM, through a launcher
# that runs rexx.wasm on any Java virtual machine and gives the module the
# imports of common/platform/java ("rexxjvm"): commands, local time, the
# host's file names (Windows' too), sockets, the shared API server.  The
# launcher is not part of ooRexx: https://github.com/JosepMariaBlasco/ooRexxjava
# (host/, Maven and Endive; its jar runs a module: java -jar rexxjvm-*.jar),
# and it is also what runs rexximage (CMAKE_CROSSCOMPILING_EMULATOR, below).
set(ORX_WASM_HOST "" CACHE STRING "The host of the WASI build: none (any WASI runtime) or java")
set_property(CACHE ORX_WASM_HOST PROPERTY STRINGS "" java)
if (ORX_WASM_HOST STREQUAL "java")
  set(ORX_WASI_HOST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/common/platform/java)
  # the file system calls the launcher does instead of WASI, in every
  # translation unit (the configuration checks see the same headers)
  set(ORX_WASI_HOST_FLAGS " -include ${ORX_WASI_HOST_DIR}/SysFileCallsJava.h")
elseif (NOT ORX_WASM_HOST STREQUAL "")
  message(FATAL_ERROR "ORX_WASM_HOST=${ORX_WASM_HOST}: a WASI host is none or java")
endif ()

# wasi-libc's emulations of what WASI preview 1 lacks: signal() for the
# signals the program raises itself, getpid(), the process clocks, mmap()
set(ORX_WASI_EMULATED SIGNAL GETPID PROCESS_CLOCKS MMAN)
set(ORX_WASI_DEFINES "")
set(ORX_WASI_LIBRARIES "")
foreach(e ${ORX_WASI_EMULATED})
  string(TOLOWER ${e} l)
  string(REPLACE "_" "-" l ${l})
  string(APPEND ORX_WASI_DEFINES " -D_WASI_EMULATED_${e}")
  # the JVM host's getpid() is the real process id (the emulated one is a
  # constant: every process would be the same session of the API server)
  if (NOT (e STREQUAL "GETPID" AND ORX_WASM_HOST STREQUAL "java"))
    string(APPEND ORX_WASI_LIBRARIES " -lwasi-emulated-${l}")
  endif ()
endforeach()

# the system headers wasi-libc lacks (common/platform/wasi), and what every
# translation unit needs (SysWasiCompat.h); native WebAssembly exceptions,
# the standardized encoding (exnref), as in the Emscripten build: ooRexx
# raises its conditions as C++ exceptions
set(ORX_WASI_COMPILE_FLAGS "-isystem ${ORX_WASI_DIR} -include ${ORX_WASI_DIR}/SysWasiCompat.h -fwasm-exceptions -mllvm -wasm-use-legacy-eh=false${ORX_WASI_DEFINES}${ORX_WASI_HOST_FLAGS}")

set(CMAKE_C_FLAGS "${ORX_WASI_COMPILE_FLAGS} ${CMAKE_C_FLAGS}")
set(CMAKE_CXX_FLAGS "${ORX_WASI_COMPILE_FLAGS} ${CMAKE_CXX_FLAGS}")

# exceptions need libunwind; memory may grow to 2 GB; the main thread's C
# stack is 8 MB, as in the Emscripten build (wasm-ld's default is 64 KB)
set(CMAKE_EXE_LINKER_FLAGS "-fwasm-exceptions -lunwind${ORX_WASI_LIBRARIES} -Wl,--max-memory=2147483648 -Wl,-z,stack-size=8388608 ${CMAKE_EXE_LINKER_FLAGS}")

# The build runs rexximage to make rexx.img, and rexximage is a module of
# the same build: it needs what runs rexx.wasm, the host's launcher (which
# gives it the host's imports) or, with no host, any WASI runtime with
# threads (wasmtime 40: wasmtime run -W threads=y,shared-memory=y,
# exceptions=y -S threads=y --dir /::/ --env PWD="$PWD").
if (NOT CMAKE_CROSSCOMPILING_EMULATOR)
  message(FATAL_ERROR "the WASI build runs rexximage: -DCMAKE_CROSSCOMPILING_EMULATOR="
          "a command that runs a module (the host's launcher, or a WASI runtime with threads)")
endif ()
