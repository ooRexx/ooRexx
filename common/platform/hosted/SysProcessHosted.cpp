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
 * SysProcess for the platforms that run inside a host: error numbers as
 * Rexx programs expect them, and the locations that the host gives.
 */

#include "SysProcess.hpp"
#include "SysWasmHost.hpp"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// WASI errno (what the Emscripten libc and wasi-libc return) -> Linux errno.  Error
// numbers reach Rexx programs (RC of CD, stream descriptions ERROR:n,
// SysMkDir, SysFileDelete, ...), which are written against the Linux values.
static const struct { int wasm; int host; } wasmErrnoTable[] =
{
    { EPERM, 1 },
    { ENOENT, 2 },
    { ESRCH, 3 },
    { EINTR, 4 },
    { EIO, 5 },
    { ENXIO, 6 },
    { E2BIG, 7 },
    { ENOEXEC, 8 },
    { EBADF, 9 },
    { ECHILD, 10 },
    { EAGAIN, 11 },
    { ENOMEM, 12 },
    { EACCES, 13 },
    { EFAULT, 14 },
    { EBUSY, 16 },
    { EEXIST, 17 },
    { EXDEV, 18 },
    { ENODEV, 19 },
    { ENOTDIR, 20 },
    { EISDIR, 21 },
    { EINVAL, 22 },
    { ENFILE, 23 },
    { EMFILE, 24 },
    { ENOTTY, 25 },
    { ETXTBSY, 26 },
    { EFBIG, 27 },
    { ENOSPC, 28 },
    { ESPIPE, 29 },
    { EROFS, 30 },
    { EMLINK, 31 },
    { EPIPE, 32 },
    { EDOM, 33 },
    { ERANGE, 34 },
    { EDEADLK, 35 },
    { ENAMETOOLONG, 36 },
    { ENOLCK, 37 },
    { ENOSYS, 38 },
    { ENOTEMPTY, 39 },
    { ELOOP, 40 },
    { ENOMSG, 42 },
    { EIDRM, 43 },
    { ENOLINK, 67 },
    { EPROTO, 71 },
    { EMULTIHOP, 72 },
    { EBADMSG, 74 },
    { EOVERFLOW, 75 },
    { EILSEQ, 84 },
    { ENOTSOCK, 88 },
    { EDESTADDRREQ, 89 },
    { EMSGSIZE, 90 },
    { EPROTOTYPE, 91 },
    { ENOPROTOOPT, 92 },
    { EPROTONOSUPPORT, 93 },
    { EAFNOSUPPORT, 97 },
    { EADDRINUSE, 98 },
    { EADDRNOTAVAIL, 99 },
    { ENETDOWN, 100 },
    { ENETUNREACH, 101 },
    { ENETRESET, 102 },
    { ECONNABORTED, 103 },
    { ECONNRESET, 104 },
    { ENOBUFS, 105 },
    { EISCONN, 106 },
    { ENOTCONN, 107 },
    { ETIMEDOUT, 110 },
    { ECONNREFUSED, 111 },
    { EHOSTUNREACH, 113 },
    { EALREADY, 114 },
    { EINPROGRESS, 115 },
    { ESTALE, 116 },
    { EDQUOT, 122 },
    { ECANCELED, 125 },
    { EOWNERDEAD, 130 },
    { ENOTRECOVERABLE, 131 },
    { ENOSTR, 60 },
    { ENODATA, 61 },
    { ETIME, 62 },
    { ENOSR, 63 },
    { EOPNOTSUPP, 95 },
    { EWOULDBLOCK, 11 },
    { ENOTSUP, 95 },
#if defined(EBFONT)
    // Linux numbers that not every C library defines (wasi-libc has none
    // of them)
    { EBFONT, 59 },
    { EBADSLT, 57 },
    { EBADRQC, 56 },
    { ENOANO, 55 },
    { ENOTBLK, 15 },
    { ECHRNG, 44 },
    { EL3HLT, 46 },
    { EL3RST, 47 },
    { ELNRNG, 48 },
    { EUNATCH, 49 },
    { ENOCSI, 50 },
    { EL2HLT, 51 },
    { EBADE, 52 },
    { EBADR, 53 },
    { EXFULL, 54 },
    { ENONET, 64 },
    { ENOPKG, 65 },
    { EREMOTE, 66 },
    { EADV, 68 },
    { ESRMNT, 69 },
    { ECOMM, 70 },
    { EDOTDOT, 73 },
    { ENOTUNIQ, 76 },
    { EBADFD, 77 },
    { EREMCHG, 78 },
    { ELIBACC, 79 },
    { ELIBBAD, 80 },
    { ELIBSCN, 81 },
    { ELIBMAX, 82 },
    { ELIBEXEC, 83 },
    { ERESTART, 85 },
    { ESTRPIPE, 86 },
    { EUSERS, 87 },
    { ESOCKTNOSUPPORT, 94 },
    { EPFNOSUPPORT, 96 },
    { ESHUTDOWN, 108 },
    { ETOOMANYREFS, 109 },
    { EHOSTDOWN, 112 },
    { EUCLEAN, 117 },
    { ENOTNAM, 118 },
    { ENAVAIL, 119 },
    { EISNAM, 120 },
    { EREMOTEIO, 121 },
    { ENOMEDIUM, 123 },
    { EMEDIUMTYPE, 124 },
    { ENOKEY, 126 },
    { EKEYEXPIRED, 127 },
    { EKEYREVOKED, 128 },
    { EKEYREJECTED, 129 },
    { ERFKILL, 132 },
    { EL2NSYNC, 45 },
    { EDEADLOCK, 35 },
    { EHWPOISON, 133 },
#endif
};

// The table indexed both ways, built once: hostErrno() and localErrno() are
// called on every file operation, and with 0 when all went well.  Each slot
// holds the first entry of the table for its value (the pairs that share a
// number, EAGAIN/EWOULDBLOCK, EOPNOTSUPP/ENOTSUP, EDEADLK/EDEADLOCK, map to
// the same value), and -1 when the table has none: those values, and those out
// of range, go through unchanged, as when the table was scanned.
class WasmErrnoIndex
{
 public:
    WasmErrnoIndex()
    {
        const size_t count = sizeof(wasmErrnoTable) / sizeof(wasmErrnoTable[0]);
        toHostSize = toLocalSize = 0;
        for (size_t i = 0; i < count; i++)
        {
            if (wasmErrnoTable[i].wasm >= toHostSize)
            {
                toHostSize = wasmErrnoTable[i].wasm + 1;
            }
            if (wasmErrnoTable[i].host >= toLocalSize)
            {
                toLocalSize = wasmErrnoTable[i].host + 1;
            }
        }
        toHost = new int[toHostSize];
        toLocal = new int[toLocalSize];
        for (int i = 0; i < toHostSize; i++)
        {
            toHost[i] = -1;
        }
        for (int i = 0; i < toLocalSize; i++)
        {
            toLocal[i] = -1;
        }
        for (size_t i = 0; i < count; i++)
        {
            if (wasmErrnoTable[i].wasm >= 0 && toHost[wasmErrnoTable[i].wasm] == -1)
            {
                toHost[wasmErrnoTable[i].wasm] = wasmErrnoTable[i].host;
            }
            if (wasmErrnoTable[i].host >= 0 && toLocal[wasmErrnoTable[i].host] == -1)
            {
                toLocal[wasmErrnoTable[i].host] = wasmErrnoTable[i].wasm;
            }
        }
    }

    static int lookup(const int *map, int size, int e)
    {
        if (e < 0 || e >= size || map[e] == -1)
        {
            return e;
        }
        return map[e];
    }

    // never freed: errno values may still be translated while the process exits
    static const WasmErrnoIndex &get()
    {
        static const WasmErrnoIndex *index = new WasmErrnoIndex();
        return *index;
    }

    int *toHost;
    int *toLocal;
    int toHostSize;
    int toLocalSize;
};


int SysProcess::hostErrno(int e)
{
    if (e != 0)
    {
        const WasmErrnoIndex &index = WasmErrnoIndex::get();
        return WasmErrnoIndex::lookup(index.toHost, index.toHostSize, e);
    }
    return e;
}

int SysProcess::localErrno(int e)
{
    if (e != 0)
    {
        const WasmErrnoIndex &index = WasmErrnoIndex::get();
        return WasmErrnoIndex::lookup(index.toLocal, index.toLocalSize, e);
    }
    return e;
}


/**
 * The directory of the Rexx libraries, as the host gives it (SysWasmHost.hpp).
 *
 * @return The directory with a trailing delimiter (never freed), or NULL if the
 *         host gives none or this file system cannot see it.
 */
const char *SysProcess::hostLibraryLocation()
{
    // WASM: the directory the host gives (SysWasmHost.hpp), if this file
    // system can see it
    char dir[PATH_MAX];
    if (orxWasmLibraryDirectory != NULL && orxWasmLibraryDirectory(dir, sizeof(dir)) && access(dir, F_OK) == 0)
    {
        char *resolved = realPath(dir);
        if (resolved != NULL)
        {
            size_t len = strlen(resolved);
            char *location = (char *)malloc(len + 2);
            if (location != NULL)
            {
                memcpy(location, resolved, len);
                // the delimiter the host ended its directory with
                char delimiter = dir[strlen(dir) - 1] == '\\' ? '\\' : '/';
                if (len == 0 || location[len - 1] != delimiter)
                {
                    location[len++] = delimiter;
                }
                location[len] = '\0';
                free(resolved);
                return location;
            }
            free(resolved);
        }
    }
    return NULL;
}


/**
 * realpath() for the platform's code: the host's (SysWasmHost.hpp), if its
 * file names are not what the C library's realpath() takes.
 *
 * @param name   The name to resolve.
 *
 * @return The resolved name (to be freed), or NULL if it does not exist.
 */
char *SysProcess::realPath(const char *name)
{
    if (orxWasmRealPath != NULL)
    {
        char buf[PATH_MAX];
        int found = orxWasmRealPath(name, buf, sizeof(buf));
        if (found >= 0)
        {
            return found ? strdup(buf) : NULL;
        }
    }
    return realpath(name, NULL);
}
