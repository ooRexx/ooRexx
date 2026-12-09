/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/*----------------------------------------------------------------------------*/
/**
 * Libraries linked into the executable; see SysLibraryHosted.hpp.
 */

#include "SysLibraryHosted.hpp"
#include <stdlib.h>
#include <string.h>

// There is no dlopen in WebAssembly.  A build may instead link libraries in
// and describe them with this table (a weak symbol: NULL in the builds that
// link none): load() finds a library by name, getProcedure() a symbol in it,
// so ::METHOD ... EXTERNAL "LIBRARY name ...", RxFuncAdd() and the
// Rexx*Dll() registrations work for them unchanged.  A library may take
// several entries (one per source file); the table ends with a NULL name.
extern "C"
{
typedef struct { const char *name; void *address; } OrxWasmStaticSymbol;
typedef struct { const char *name; const OrxWasmStaticSymbol *symbols; } OrxWasmStaticLibrary;
const OrxWasmStaticLibrary *orx_wasm_static_libraries(void) __attribute__((weak));
}

/**
 * Return the first static library entry called name, or NULL.
 */
static const OrxWasmStaticLibrary *findStaticLibrary(const char *name)
{
    if (orx_wasm_static_libraries == NULL)
    {
        return NULL;
    }
    for (const OrxWasmStaticLibrary *l = orx_wasm_static_libraries(); l->name != NULL; l++)
    {
        if (strcmp(l->name, name) == 0)
        {
            return l;
        }
    }
    return NULL;
}

/**
 * Is this handle one of the static library entries?
 */
static bool isStaticLibrary(void *handle)
{
    if (handle == NULL || orx_wasm_static_libraries == NULL)
    {
        return false;
    }
    for (const OrxWasmStaticLibrary *l = orx_wasm_static_libraries(); l->name != NULL; l++)
    {
        if ((void *)l == handle)
        {
            return true;
        }
    }
    return false;
}


/**
 * Find a library linked in.
 *
 * @param name   The library name.
 *
 * @return Its handle, or NULL if no such library is linked in.
 */
void *SysLibraryHosted::find(const char *name)
{
    return (void *)findStaticLibrary(name);
}


/**
 * Is this the handle of a library linked in?
 */
bool SysLibraryHosted::owns(void *handle)
{
    return isStaticLibrary(handle);
}


/**
 * Resolve a named procedure in a library linked in.
 *
 * @param libraryHandle   A handle that find() returned.
 * @param name            The procedure name.
 *
 * @return The procedure's address, or NULL.
 */
void *SysLibraryHosted::getProcedure(void *libraryHandle, const char *name)
{
    const char *library = ((const OrxWasmStaticLibrary *)libraryHandle)->name;
    for (const OrxWasmStaticLibrary *l = (const OrxWasmStaticLibrary *)libraryHandle; l->name != NULL; l++)
    {
        if (strcmp(l->name, library) != 0)
        {
            continue;
        }
        for (const OrxWasmStaticSymbol *s = l->symbols; s->name != NULL; s++)
        {
            if (strcmp(s->name, name) == 0)
            {
                return s->address;
            }
        }
    }
    return NULL;
}
