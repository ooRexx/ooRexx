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
 * SysProcess under Node: the host function (SysWasmHost.hpp) for the
 * executable.
 */

#include "SysProcessEmscripten.hpp"
#include "SysWasmHost.hpp"
#include <emscripten.h>
#include <string.h>

/**
 * The host function for .RexxInfo~executable (SysWasmHost.hpp): the `rexx`
 * launcher next to rexx.js, if this file system can see it (NODERAWFS).
 */
extern "C" int orxWasmExecutablePath(char *buf, int size)
{
    if (size < 5 || !wasmScriptDirectory(buf, size - 5))
    {
        return 0;
    }
    strcat(buf, "rexx");
    return 1;
}
