# Run by TestLibrariesHosted.cmake (cmake -P) once the libraries of
# testbinaries/ are compiled as they are (the target orxtest_probe), to
# write the sources that link them into one executable:
#
# - for each library, NAME-names.h: the names that more than one library
#   defines (RexxGetPackage, the TestXxx functions that orxfunction and
#   orxmethod both have, ...), each defined to a name with the library's
#   prefix (orxfunction__TestInt8Arg), so that they no longer clash;
# - for each source, a wrapper that includes that header, the source, and
#   after it the table of the source's entry points (the names as written,
#   so the header gives each one the library's own address);
# - orxtest-static-libraries.cpp: orx_wasm_static_libraries(), the table
#   that common/platform/hosted/SysLibraryHosted.cpp looks up in place of
#   dlopen/dlsym;
# - orxtest-rexxinstance.cpp and orxtest-detach_root_terminate.cpp: those
#   programs as tools of the rexx executable (rexx.js --orx-wasm-TOOL),
#   rexxinstance with the names of orxexits, the library it links.
#
# Variables: NM (llvm-nm), SOURCE_DIR (testbinaries/), OUTPUT_DIR, UNITS
# (LIBRARY:SOURCE|..., in the order of the target's sources) and OBJECTS
# (its objects, OBJ|OBJ|..., in the same order).  A file is rewritten only
# when its content changes.

string(REPLACE "|" ";" units "${UNITS}")
string(REPLACE "|" ";" objects "${OBJECTS}")
list(LENGTH units unit_count)
list(LENGTH objects object_count)
if (NOT unit_count EQUAL object_count)
  message(FATAL_ERROR "StaticTables.cmake: ${unit_count} sources, ${object_count} objects")
endif ()
math(EXPR last "${unit_count} - 1")

function (write_if_changed file content)
  file(WRITE "${file}.new" "${content}")
  execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${file}.new" "${file}")
  file(REMOVE "${file}.new")
endfunction ()

# pass 1: what each source defines.  The identifier of a C++ name is taken
# from its mangling (_Z<length><name>...): the TestXxx_impl functions that
# the RexxMethodN/RexxRoutineN macros define are C++ functions.
set(libraries "")
foreach (i RANGE ${last})
  list(GET units ${i} unit)
  list(GET objects ${i} object)
  string(REGEX REPLACE ":.*" "" library "${unit}")
  list(APPEND libraries ${library})
  execute_process(COMMAND ${NM} --defined-only --extern-only "${object}"
                  OUTPUT_VARIABLE listing RESULT_VARIABLE rc)
  if (NOT rc EQUAL 0)
    message(FATAL_ERROR "StaticTables.cmake: ${NM} ${object} failed")
  endif ()
  string(REPLACE "\n" ";" lines "${listing}")
  set(entries_${i} "")
  foreach (line IN LISTS lines)
    if (NOT line MATCHES "^[0-9a-fA-F]* *([TDBR]) (.+)$")
      continue ()
    endif ()
    set(type ${CMAKE_MATCH_1})
    set(name ${CMAKE_MATCH_2})
    if (name MATCHES "^_Z([0-9]+)(.*)$")
      string(SUBSTRING "${CMAKE_MATCH_2}" 0 ${CMAKE_MATCH_1} identifier)
    elseif (name MATCHES "^_Z")
      continue ()
    else ()
      set(identifier ${name})
      # the entry points: functions with C names
      if (type STREQUAL "T" AND NOT name MATCHES "^__")
        list(APPEND entries_${i} ${name})
      endif ()
    endif ()
    list(APPEND defined_${identifier} ${library})
    list(APPEND identifiers ${identifier})
  endforeach ()
endforeach ()
list(REMOVE_DUPLICATES libraries)
list(REMOVE_DUPLICATES identifiers)

# the names that more than one library defines
set(clashes "")
foreach (identifier IN LISTS identifiers)
  list(REMOVE_DUPLICATES defined_${identifier})
  list(LENGTH defined_${identifier} n)
  if (n GREATER 1)
    list(APPEND clashes ${identifier})
  endif ()
endforeach ()
list(SORT clashes)

foreach (library IN LISTS libraries)
  set(text "/* the names ${library} shares with other test libraries (generated) */\n")
  foreach (identifier IN LISTS clashes)
    string(APPEND text "#define ${identifier} ${library}__${identifier}\n")
  endforeach ()
  write_if_changed("${OUTPUT_DIR}/${library}-names.h" "${text}")
endforeach ()

# pass 2: each source with its table, in one translation unit
set(table_names "")
foreach (i RANGE ${last})
  list(GET units ${i} unit)
  string(REGEX REPLACE ":.*" "" library "${unit}")
  string(REGEX REPLACE ".*:" "" source "${unit}")
  get_filename_component(extension "${source}" EXT)
  set(table orx_wasm_static_${i})
  set(text "/* ${source} with its table of entry points (generated) */\n")
  string(APPEND text "#include \"${library}-names.h\"\n")
  if (NOT extension STREQUAL ".c")
    # the macros that put a name in a method or routine table: the name
    # as written, not the one with the prefix
    string(APPEND text "#include <oorexxapi.h>\n"
        "#undef REXX_METHOD\n"
        "#define REXX_METHOD(n, e) { METHOD_TYPED_STYLE, 0, #n, (void *)e, 0, 0 }\n"
        "#undef REXX_TYPED_ROUTINE\n"
        "#define REXX_TYPED_ROUTINE(n, e) { ROUTINE_TYPED_STYLE, 0, #n, (void *)e, 0, 0 }\n"
        "#undef REXX_CLASSIC_ROUTINE\n"
        "#define REXX_CLASSIC_ROUTINE(n, e) { ROUTINE_CLASSIC_STYLE, 0, #n, (void *)e, 0, 0 }\n")
  endif ()
  string(APPEND text "#include \"${SOURCE_DIR}/${source}\"\n\n"
      "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
      "typedef struct { const char *name; void *address; } OrxWasmStaticSymbol;\n"
      "extern const OrxWasmStaticSymbol ${table}[];\n"
      "const OrxWasmStaticSymbol ${table}[] =\n{\n")
  list(SORT entries_${i})
  foreach (name IN LISTS entries_${i})
    string(APPEND text "    { \"${name}\", (void *)&${name} },\n")
  endforeach ()
  string(APPEND text "    { 0, 0 }\n};\n#ifdef __cplusplus\n}\n#endif\n")
  write_if_changed("${OUTPUT_DIR}/orxtest-${i}${extension}" "${text}")
  list(APPEND table_names "${library}:${table}")
endforeach ()

string(CONCAT text "/* the test libraries linked in, for SysLibraryHosted.cpp (generated) */\n"
    "extern \"C\"\n{\n"
    "typedef struct { const char *name; void *address; } OrxWasmStaticSymbol;\n"
    "typedef struct { const char *name; const OrxWasmStaticSymbol *symbols; } OrxWasmStaticLibrary;\n")
foreach (entry IN LISTS table_names)
  string(REGEX REPLACE ".*:" "" table "${entry}")
  string(APPEND text "extern const OrxWasmStaticSymbol ${table}[];\n")
endforeach ()
string(APPEND text "const OrxWasmStaticLibrary *orx_wasm_static_libraries(void)\n{\n"
    "    static const OrxWasmStaticLibrary libraries[] =\n    {\n")
foreach (entry IN LISTS table_names)
  string(REGEX REPLACE ":.*" "" library "${entry}")
  string(REGEX REPLACE ".*:" "" table "${entry}")
  string(APPEND text "        { \"${library}\", ${table} },\n")
endforeach ()
string(APPEND text "        { 0, 0 }\n    };\n    return libraries;\n}\n}\n")
write_if_changed("${OUTPUT_DIR}/orxtest-static-libraries.cpp" "${text}")

# the programs run as commands, as tools of the rexx executable
string(CONCAT text "/* rexxinstance as a tool (generated) */\n"
    "#include \"orxexits-names.h\"\n"
    "#define main orxWasmRexxinstanceMain\n"
    "#include \"${SOURCE_DIR}/rexxinstance.cpp\"\n")
write_if_changed("${OUTPUT_DIR}/orxtest-rexxinstance.cpp" "${text}")
string(CONCAT text "/* detach_root_terminate as a tool (generated) */\n"
    "#define main orxWasmDetachRootTerminateMain\n"
    "#include \"${SOURCE_DIR}/detach_root_terminate.cpp\"\n")
write_if_changed("${OUTPUT_DIR}/orxtest-detach_root_terminate.cpp" "${text}")
