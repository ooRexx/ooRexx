/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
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
/**
 * rxwasmsys: the native side of wasmsystem.cls, for every WebAssembly build
 * (ORX_WASM).  What the build knows (the toolchain, its version, the target)
 * is answered here; what only the host knows is asked of it
 * (orxWasmHostInfo(), SysWasmHost.hpp).
 *
 * A toolchain other than Emscripten names itself and its version with the
 * compile definitions ORX_WASM_TOOLCHAIN and ORX_WASM_TOOLCHAIN_VERSION
 * (strings); without them both are empty.
 */

#include "oorexxapi.h"
#include "SysWasmHost.hpp"
#include <stdio.h>
#include <strings.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten/version.h>
#endif

#if !defined(ORX_WASM_TOOLCHAIN)
#if defined(__EMSCRIPTEN__)
#define ORX_WASM_TOOLCHAIN "Emscripten"
#else
#define ORX_WASM_TOOLCHAIN ""
#endif
#endif

#if !defined(ORX_WASM_TOOLCHAIN_VERSION) && !defined(__EMSCRIPTEN__)
#define ORX_WASM_TOOLCHAIN_VERSION ""
#endif

#if defined(__wasm64__)
#define ORX_WASM_ARCH "wasm64"
#else
#define ORX_WASM_ARCH "wasm32"
#endif

// the target, as its triple names the system: Emscripten's, or WASI's
// preview (with threads or not)
#if defined(__EMSCRIPTEN__)
#define ORX_WASM_TARGET ORX_WASM_ARCH "-emscripten"
#elif defined(__wasip2__)
#define ORX_WASM_TARGET ORX_WASM_ARCH "-wasip2"
#elif defined(__wasi__) && defined(_REENTRANT)
#define ORX_WASM_TARGET ORX_WASM_ARCH "-wasip1-threads"
#elif defined(__wasi__)
#define ORX_WASM_TARGET ORX_WASM_ARCH "-wasip1"
#else
#define ORX_WASM_TARGET ORX_WASM_ARCH
#endif


/**
 * WasmSystemInfo(key): what wasmsystem.cls asks.  The keys: TOOLCHAIN,
 * TOOLCHAINVERSION, TARGET (from the build), RUNTIME, RUNTIMEVERSION,
 * HOSTVERSION (from the host).  An unknown key, or one with no answer, gives
 * the null string.
 */
RexxRoutine1(RexxStringObject, WasmSystemInfo, CSTRING, key)
{
    if (strcasecmp(key, "toolchain") == 0)
    {
        return context->NewStringFromAsciiz(ORX_WASM_TOOLCHAIN);
    }
    if (strcasecmp(key, "toolchainversion") == 0)
    {
#if defined(ORX_WASM_TOOLCHAIN_VERSION)
        return context->NewStringFromAsciiz(ORX_WASM_TOOLCHAIN_VERSION);
#else
        char version[32];
        snprintf(version, sizeof(version), "%d.%d.%d",
                 __EMSCRIPTEN_major__, __EMSCRIPTEN_minor__, __EMSCRIPTEN_tiny__);
        return context->NewStringFromAsciiz(version);
#endif
    }
    if (strcasecmp(key, "target") == 0)
    {
        return context->NewStringFromAsciiz(ORX_WASM_TARGET);
    }
    if (strcasecmp(key, "runtime") == 0 || strcasecmp(key, "runtimeversion") == 0 ||
        strcasecmp(key, "hostversion") == 0)
    {
        // the host's keys are in lowercase
        char hostKey[16];
        snprintf(hostKey, sizeof(hostKey), "%s", key);
        for (char *p = hostKey; *p != '\0'; p++)
        {
            if (*p >= 'A' && *p <= 'Z')
            {
                *p += 'a' - 'A';
            }
        }
        char answer[256];
        if (orxWasmHostInfo != NULL && orxWasmHostInfo(hostKey, answer, sizeof(answer)) == 1)
        {
            return context->NewStringFromAsciiz(answer);
        }
    }
    return context->NullString();
}


RexxRoutineEntry rxwasmsys_functions[] =
{
    REXX_TYPED_ROUTINE(WasmSystemInfo, WasmSystemInfo),
    REXX_LAST_ROUTINE()
};

RexxPackageEntry rxwasmsys_package_entry =
{
    STANDARD_PACKAGE_HEADER
    REXX_INTERPRETER_5_0_0,
    "rxwasmsys",                         // name of the package
    "1.0",                               // package information
    NULL,                                // no load/unload functions
    NULL,
    rxwasmsys_functions,                 // the exported functions
    NULL                                 // no methods
};

// package loading stub (nothing when linked into the interpreter)
OOREXX_GET_PACKAGE(rxwasmsys);
