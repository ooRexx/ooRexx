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
 * SysProcess under Node: the host functions (SysWasmHost.hpp) for the
 * executable, and what Node answers when it runs on Windows.
 */

#include "SysProcessNode.hpp"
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
    // (Windows: rexx.cmd; the target rexx_node makes both)
    if (size < 9 || !wasmScriptDirectory(buf, size - 9))
    {
        return 0;
    }
    strcat(buf, nodeWindowsHost() ? "rexx.cmd" : "rexx");
    return 1;
}


EM_JS(int, wasmWindowsHost, (void), {
    return (typeof process === 'object' && process.versions && process.versions.node &&
            process.platform === 'win32') ? 1 : 0;
});

/**
 * True when running under Node on Windows.  The file system is then the
 * host's (NODERAWFS), whose names are Windows names; what a Windows host
 * answers the interpreter is in platform/hosted (SysFileSystemWindowsHost.cpp,
 * SystemCommandsWindowsHost.cpp).
 */
bool nodeWindowsHost()
{
    static int windows = -1;
    if (windows < 0)
    {
        windows = wasmWindowsHost();
    }
    return windows != 0;
}


// the host's realpath (Node's fs.realpathSync), into buf
EM_JS(int, wasmRealPath, (const char *name, char *buf, int size), {
    try
    {
        var r = require('fs').realpathSync(UTF8ToString(name));
        if (lengthBytesUTF8(r) >= size) return 0;
        stringToUTF8(r, buf, size);
        return 1;
    }
    catch (e)
    {
        return 0;
    }
});
/**
 * The host function for realpath() (SysWasmHost.hpp).  On a Windows host
 * musl's realpath() cannot work (it takes C:/dir as a relative name), so
 * Node is asked; anywhere else the C library's is the one to use.
 */
extern "C" int orxWasmRealPath(const char *name, char *buf, int size)
{
    if (!nodeWindowsHost())
    {
        return -1;
    }
    return wasmRealPath(name, buf, size) ? 1 : 0;
}


// the last name of an existing file as Windows stores it (Node's
// fs.realpathSync.native(), GetFinalPathNameByHandle()), into buf
EM_JS(int, wasmStoredName, (const char *name, char *buf, int size), {
    try
    {
        var r = require('path').win32.basename(require('fs').realpathSync.native(UTF8ToString(name)));
        if (lengthBytesUTF8(r) >= size) return 0;
        stringToUTF8(r, buf, size);
        return 1;
    }
    catch (e)
    {
        return 0;
    }
});
/**
 * The host function for the name a Windows host's file system stores
 * (SysWasmHost.hpp), asked when a directory does not list a name as it is
 * written: an 8.3 name (PROGRA~1), whose long name Windows gives.  Only on
 * a Windows host.
 */
extern "C" int orxWasmStoredName(const char *name, char *buf, int size)
{
    if (!nodeWindowsHost())
    {
        return 0;
    }
    return wasmStoredName(name, buf, size);
}


/**
 * The host function for the names of environment variables (SysWasmHost.hpp):
 * on Windows they are case-insensitive; common/platform/node/node-pre.js gives the runtime
 * the host's in upper case.
 */
extern "C" int orxWasmEnvironmentCaseless()
{
    return nodeWindowsHost() ? 1 : 0;
}


/**
 * The host function for what a signal does to a sleep (SysWasmHost.hpp): on
 * Windows a Ctrl-C does not end a SysSleep.
 */
extern "C" int orxWasmSignalEndsSleeps()
{
    return nodeWindowsHost() ? 0 : 1;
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
