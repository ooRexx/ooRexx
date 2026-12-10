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
 * The programs of testbinaries/ that the test suite runs as commands
 * (rexxinstance, detach_root_terminate), linked into the rexx executable of
 * a test build as tools: rexx --orx-wasm-TOOL arguments.  They answer the
 * weak hook of utilities/rexx/platform/hosted/RexxTools.cpp.
 */

#include <string.h>

int orxWasmRexxinstanceMain(int argc, char **argv);
int orxWasmDetachRootTerminateMain(int argc, char **argv);

extern "C" bool orxWasmExtraTool(const char *tool, int argc, char **argv, int *rc)
{
    if (strcmp(tool, "rexxinstance") == 0)
    {
        *rc = orxWasmRexxinstanceMain(argc, argv);
        return true;
    }
    if (strcmp(tool, "detach_root_terminate") == 0)
    {
        *rc = orxWasmDetachRootTerminateMain(argc, argv);
        return true;
    }
    return false;
}
