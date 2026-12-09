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
#include <unistd.h>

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


/*
 * getpid()/getppid(): Emscripten's runtime answers constants (42/41).  Under
 * Node they are the real process ids: the RexxAPI daemon keys sessions by
 * pid, so all the processes would otherwise share one session;
 * SysQueryProcess and friends report them too.  Anywhere else, the
 * constants.  These override weak definitions in Emscripten's libc.
 */
EM_JS(int, wasmProcessId, (int parent), {
    if (typeof process === 'object' && process.versions && process.versions.node)
    {
        return parent ? process.ppid : process.pid;
    }
    return parent ? 41 : 42;
});

extern "C" pid_t __syscall_getpid()
{
    static pid_t pid = 0;
    if (pid == 0)
    {
        pid = (pid_t)wasmProcessId(0);
    }
    return pid;
}

extern "C" pid_t __syscall_getppid()
{
    return (pid_t)wasmProcessId(1);
}
