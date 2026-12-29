/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 1995, 2004 IBM Corporation. All rights reserved.             */
/* Copyright (c) 2005-2026 Rexx Language Association. All rights reserved.    */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/* Redistribution and use in source and binary forms, with or                 */
/* without modification, are permitted provided that the following            */
/* conditions are met:                                                        */
/*                                                                            */
/* Redistributions of source code must retain the above copyright             */
/* notice, this list of conditions and the following disclaimer.              */
/* Redistributions in binary form must reproduce the above copyright          */
/* notice, this list of conditions and the following disclaimer in            */
/* the documentation and/or other materials provided with the distribution.   */
/*                                                                            */
/* Neither the name of Rexx Language Association nor the names                */
/* of its contributors may be used to endorse or promote products             */
/* derived from this software without specific prior written permission.      */
/*                                                                            */
/* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS        */
/* "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT          */
/* LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS          */
/* FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT   */
/* OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,      */
/* SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED   */
/* TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,        */
/* OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY     */
/* OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING    */
/* NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS         */
/* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.               */
/*                                                                            */
/*----------------------------------------------------------------------------*/
/******************************************************************************/
/* REXX Shared runtime                                                        */
/*                                                                            */
/* Unix implementation of the SysLibrary                                      */
/*                                                                            */
/******************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "SysLibrary.hpp"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <dlfcn.h>
#if defined(ORX_WASM)
#include "SysLibraryHosted.hpp"     // libraries linked in (platform/hosted)
#endif


#define MAX_LIBRARY_NAME_LENGTH 250
#define LIBARY_NAME_BUFFER_LENGTH (1 + MAX_LIBRARY_NAME_LENGTH + sizeof("/usr/local/lib/lib") + sizeof(ORX_SHARED_LIBRARY_EXT))

SysLibrary::SysLibrary()
{
    libraryHandle = NULL;
}


void * SysLibrary::getProcedure(
  const char *name)                      /* required procedure name           */
/******************************************************************************/
/* Function:  Resolve a named procedure in a library                          */
/******************************************************************************/
{
#if defined(ORX_WASM)
    if (SysLibraryHosted::owns(libraryHandle))
    {
        return SysLibraryHosted::getProcedure(libraryHandle, name);
    }
#endif
    return dlsym(libraryHandle, name);
}


bool SysLibrary::load(
    const char *name)                    /* required library name             */
/******************************************************************************/
/* Function:  Load a named library, returning success/failure flag            */
/******************************************************************************/
{
    char nameBuffer[LIBARY_NAME_BUFFER_LENGTH];

    if (strlen(name) > MAX_LIBRARY_NAME_LENGTH)
    {
        return false;
    }

#if defined(ORX_WASM)
    void *linkedIn = SysLibraryHosted::find(name);
    if (linkedIn != NULL)
    {
        libraryHandle = linkedIn;
        return true;
    }
#endif

    snprintf(nameBuffer, LIBARY_NAME_BUFFER_LENGTH, "lib%s%s", name, ORX_SHARED_LIBRARY_EXT);
    // try loading directly
    libraryHandle = dlopen(nameBuffer, RTLD_LAZY);
#ifdef __APPLE__
    // if not found, then try from /usr/local/lib: macOS itself searches it only
    // for programs that were built with the SDK of an older macOS
    if (libraryHandle == NULL)
    {
        snprintf(nameBuffer, LIBARY_NAME_BUFFER_LENGTH, "/usr/local/lib/lib%s%s", name, ORX_SHARED_LIBRARY_EXT);
        libraryHandle = dlopen(nameBuffer, RTLD_LAZY);
    }
#endif
    // if not found, then try from /usr/lib
    if (libraryHandle == NULL)
    {
        snprintf(nameBuffer, LIBARY_NAME_BUFFER_LENGTH, "/usr/lib/lib%s%s", name, ORX_SHARED_LIBRARY_EXT);
        libraryHandle = dlopen(nameBuffer, RTLD_LAZY);
        // still can't find it?
        if (libraryHandle == NULL)
        {
            return false;
        }
    }
    return true;     // loaded successfully
}


/**
 * Find the ooRexx package loader (RexxGetPackage) of the library that
 * contains an address, if that library is an ooRexx package.
 *
 * @param address An address in code, e.g. a resolved entry point.
 *
 * @return The library's RexxGetPackage entry point, or NULL if the address is
 *         not in a library, the library is not an ooRexx package, or this
 *         cannot be found out on this system.
 */
void *SysLibrary::getPackageLoader(void *address)
{
#ifdef HAVE_DLADDR
    Dl_info info;
    if (dladdr(address, &info) == 0 || info.dli_fname == NULL)
    {
        return NULL;
    }
    // the library is already loaded (the address is in it): this only gets
    // a handle for it, and the dlclose() below gives that handle back
#ifdef RTLD_NOLOAD
    void *handle = dlopen(info.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
#else
    void *handle = dlopen(info.dli_fname, RTLD_LAZY);
#endif
    if (handle == NULL)
    {
        return NULL;
    }
    void *loader = dlsym(handle, "RexxGetPackage");
    dlclose(handle);
    return loader;
#else
    return NULL;
#endif
}


/**
 * Free a loaded library if the library is still loaded.
 *
 * @return True if we unloaded ok, false otherwise.
 */
bool SysLibrary::unload()
{
#if defined(ORX_WASM)
    if (SysLibraryHosted::owns(libraryHandle))
    {
        return true;           // linked in: nothing to unload
    }
#endif
    if (libraryHandle != NULL)
    {
        dlclose(libraryHandle);
        return true;
    }
    return false;
}
