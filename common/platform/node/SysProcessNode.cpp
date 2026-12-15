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
#include <errno.h>
#include <string.h>
#include <sys/resource.h>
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


/*
 * The process's group, priority and use of resources: Emscripten's runtime
 * answers constants (42; 0, and EPERM to set it; 1 second of user time and 3
 * of system time).  Under Node they are the host's; anywhere else they are not
 * known (ENOSYS).  SysQueryProcess and SysSetPriority.
 */

// 1 under Node
EM_JS(int, wasmUnderNode, (void), {
    return (typeof process === 'object' && process.versions && process.versions.node) ? 1 : 0;
});

// the group of a process: the fifth field of Linux's /proc/PID/stat (the
// second, the program's name in parentheses, may have anything in it), or
// what ps says; -1 when neither answers.  A Windows process has no group
EM_JS(int, wasmProcessGroup, (int pid), {
    if (process.platform === 'win32') return -1;
    pid = pid || process.pid;
    var group = NaN;
    try
    {
        var stat = require('fs').readFileSync('/proc/' + pid + '/stat', 'latin1');
        group = parseInt(stat.slice(stat.lastIndexOf(')') + 2).split(' ')[2], 10);
    }
    catch (e)
    {
        try
        {
            group = parseInt(require('child_process').execFileSync('ps', ['-o', 'pgid=', '-p', String(pid)],
                {encoding: 'latin1', stdio: ['ignore', 'pipe', 'ignore']}), 10);
        }
        catch (e2) { }
    }
    return group >= 0 ? group : -1;
});

extern "C" pid_t __syscall_getpgid(pid_t pid)
{
    int group = wasmUnderNode() ? wasmProcessGroup(pid) : -1;
    return group < 0 ? -ENOSYS : group;
}

// the nice value (-20 to 19), or -100 when Node cannot tell
EM_JS(int, wasmGetPriority, (void), {
    try { return require('os').getPriority(0); } catch (e) { return -100; }
});

// the C library takes 20 - nice from the system
extern "C" int __syscall_getpriority(int which, id_t who)
{
    int nice = which == PRIO_PROCESS && who == 0 && wasmUnderNode() ? wasmGetPriority() : -100;
    return nice == -100 ? -ENOSYS : 20 - nice;
}

// 0, 1 not permitted (EPERM), 2 not permitted to raise it (EACCES).  On Linux
// a priority is a thread's: the calling one's (0), and the main one's, which
// is what other programs see as the process's
EM_JS(int, wasmSetPriority, (int nice), {
    try
    {
        require('os').setPriority(0, nice);
        require('os').setPriority(process.pid, nice);
        return 0;
    }
    catch (e)
    {
        return (e.code === 'EACCES' || (e.info && e.info.code === 'EACCES')) ? 2 : 1;
    }
});

extern "C" int __syscall_setpriority(int which, id_t who, int prio)
{
    if (which != PRIO_PROCESS || who != 0 || !wasmUnderNode())
    {
        return -EPERM;
    }
    // the system takes a value out of range as the nearest one; Node does not
    int rc = wasmSetPriority(prio < -20 ? -20 : prio > 19 ? 19 : prio);
    return rc == 0 ? 0 : rc == 2 ? -EACCES : -EPERM;
}

// process.resourceUsage() into seven doubles: the user and system time (in
// microseconds), the most memory (KB), the page faults, the swaps and the
// signals
EM_JS(int, wasmResourceUsage, (double *usage), {
    try
    {
        var u = process.resourceUsage();
        [u.userCPUTime, u.systemCPUTime, u.maxRSS, u.minorPageFault, u.majorPageFault,
         u.swappedOut, u.signalsCount].forEach(function(value, i) { HEAPF64[(usage >> 3) + i] = value; });
        return 1;
    }
    catch (e)
    {
        return 0;
    }
});

extern "C" int __syscall_getrusage(int who, struct rusage *usage)
{
    double values[7];
    if (who != RUSAGE_SELF || !wasmUnderNode() || !wasmResourceUsage(values))
    {
        return -ENOSYS;
    }
    memset(usage, 0, sizeof(*usage));
    usage->ru_utime.tv_sec = (time_t)(values[0] / 1000000);
    usage->ru_utime.tv_usec = (suseconds_t)((long long)values[0] % 1000000);
    usage->ru_stime.tv_sec = (time_t)(values[1] / 1000000);
    usage->ru_stime.tv_usec = (suseconds_t)((long long)values[1] % 1000000);
    usage->ru_maxrss = (long)values[2];
    usage->ru_minflt = (long)values[3];
    usage->ru_majflt = (long)values[4];
    usage->ru_nswap = (long)values[5];
    usage->ru_nsignals = (long)values[6];
    return 0;
}
