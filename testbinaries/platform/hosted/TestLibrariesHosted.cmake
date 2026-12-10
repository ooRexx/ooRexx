# The test suite's native libraries on the platforms that run inside a host
# (ORX_WASM), included by testbinaries/CMakeLists.txt in place of the shared
# libraries and executables it builds elsewhere.
#
# There is no dlopen in WebAssembly: the libraries (orxfunction, orxmethod,
# orxclassic, orxclassic1, orxexits, orxinvocation) are linked into a test
# build of the rexx executable, and described by orx_wasm_static_libraries(),
# the table that common/platform/hosted/SysLibraryHosted.cpp looks up, so that
# ::METHOD ... EXTERNAL "LIBRARY orxmethod ...", RxFuncAdd(...) and
# RexxRegister*Dll(..., "orxexits", ...) find them by name.  The programs the
# suite runs as commands, rexxinstance and detach_root_terminate, are tools of
# the same executable (utilities/rexx/platform/hosted/RexxTools.cpp).
#
# Two static libraries, for a runtime to link in whole into its test build
# (cmake/wasm-emscripten.cmake: the targets rexx_node_test, rexx_web_test):
#   orxtest_libraries   the libraries and the table
#   orxtest_tools       rexxinstance and detach_root_terminate
# None of them is built unless a target that needs it is.
#
# The libraries define some of the same names: each is first compiled as it
# is (orxtest_probe), StaticTables.cmake lists what each defines and writes a
# wrapper per source that gives the shared names a prefix per library, with
# the table of the source's entry points; those wrappers are compiled again.

# library:source, as the libraries are built elsewhere (orxexits has two)
set(orxtest_units orxfunction:orxfunction.cpp orxmethod:orxmethod.cpp
    orxclassic:orxclassic.cpp orxclassic1:orxclassic1.c
    orxexits:orxclassicexits.cpp orxexits:orxinstance.cpp
    orxinvocation:orxinvocation.cpp)

set(orxtest_sources "")
set(orxtest_wrappers "")
set(orxtest_index 0)
foreach (orxtest_unit IN LISTS orxtest_units)
  string(REGEX REPLACE ".*:" "" orxtest_source "${orxtest_unit}")
  get_filename_component(orxtest_extension "${orxtest_source}" EXT)
  list(APPEND orxtest_sources ${PROJECT_SOURCE_DIR}/${orxtest_source})
  list(APPEND orxtest_wrappers ${CMAKE_CURRENT_BINARY_DIR}/orxtest-${orxtest_index}${orxtest_extension})
  math(EXPR orxtest_index "${orxtest_index} + 1")
endforeach ()
string(REPLACE ";" "|" orxtest_unit_arg "${orxtest_units}")

# the compile options of librexx (Emscripten: threads, its exceptions)
get_target_property(orxtest_options rexx COMPILE_OPTIONS)
if (NOT orxtest_options)
  set(orxtest_options "")
endif ()

macro (orxtest_library target)
  add_library(${target} ${ARGN})
  target_include_directories(${target} PRIVATE
      ${build_api_dir}
      ${build_api_platform_dir}
      ${PROJECT_SOURCE_DIR}
      ${CMAKE_CURRENT_BINARY_DIR})
  target_compile_options(${target} PRIVATE ${orxtest_options})
endmacro ()

# pass 1: the libraries as they are, to see what each defines
orxtest_library(orxtest_probe OBJECT EXCLUDE_FROM_ALL ${orxtest_sources})

set(orxtest_generated ${orxtest_wrappers}
    ${CMAKE_CURRENT_BINARY_DIR}/orxtest-static-libraries.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/orxtest-rexxinstance.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/orxtest-detach_root_terminate.cpp)
add_custom_command(OUTPUT ${orxtest_generated}
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}
        "-DUNITS=${orxtest_unit_arg}"
        "-DOBJECTS=$<JOIN:$<TARGET_OBJECTS:orxtest_probe>,|>"
        -P ${PROJECT_SOURCE_DIR}/platform/hosted/StaticTables.cmake
    DEPENDS orxtest_probe $<TARGET_OBJECTS:orxtest_probe>
        ${PROJECT_SOURCE_DIR}/platform/hosted/StaticTables.cmake
    COMMENT "Linking the test libraries in: their names and tables"
    VERBATIM)

# pass 2: the wrappers
orxtest_library(orxtest_libraries STATIC EXCLUDE_FROM_ALL ${orxtest_wrappers}
    ${CMAKE_CURRENT_BINARY_DIR}/orxtest-static-libraries.cpp)
orxtest_library(orxtest_tools STATIC EXCLUDE_FROM_ALL
    ${CMAKE_CURRENT_BINARY_DIR}/orxtest-rexxinstance.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/orxtest-detach_root_terminate.cpp
    ${PROJECT_SOURCE_DIR}/platform/hosted/TestToolsHosted.cpp)

# provoke_locks.rex, as elsewhere (the program it runs is native only)
configure_file(${PROJECT_SOURCE_DIR}/provoke_locks.rex
               ${CMAKE_BINARY_DIR}/bin/provoke_locks.rex COPYONLY)
