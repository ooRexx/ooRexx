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
 * RexxUtil on the platforms that run inside a host: what its functions
 * answer on a host whose system is not the one the platform's code (Unix) is
 * written for, and the message catalogs, which the C libraries of WebAssembly
 * do not read.
 */

#ifndef SysRexxUtilHosted_Included
#define SysRexxUtilHosted_Included

#include "oorexxapi.h"
#include <stddef.h>
#include <time.h>

class HostRexxUtil
{
 public:
    // SysGetErrorText(): the host's text for an error code of its own, empty
    // if it has none; false if the host cannot tell
    virtual bool errorText(int code, char *buffer, size_t size) = 0;
    // SysQueryProcess("PPRIO"): the name of the priority of a nice value
    virtual const char *priorityName(int nice) = 0;
    // SysSetPriority(): its arguments are the host's, its return code too
    virtual int setPriority(RexxCallContext *context, RexxObjectPtr priorityClass, RexxObjectPtr level) = 0;
    // SysCls(): its return code
    virtual int clearScreen() = 0;
    // SysSetFileDateTime(): whether the host takes this date and time
    virtual bool validTime(const struct tm *time) = 0;
    // SysGetFileDateTime(): the letters of the times that a file has
    virtual const char *timeSelectors() = 0;
};

// a host that has a system of its own defines this (weak), and gives it or
// NULL
HostRexxUtil *orxWasmRexxUtil() __attribute__((weak));
// the host's, or NULL: Unix
HostRexxUtil *hostRexxUtil();
// a Windows host's, for the hosts that can run on one
// (SysRexxUtilWindowsHost.cpp)
HostRexxUtil *windowsHostRexxUtil();

// What readCatalogMessage() found
typedef enum
{
    CATALOG_MESSAGE,          // the message
    CATALOG_NOT_FOUND,        // no such catalog, or a file that is not one
    CATALOG_INVALID,          // a catalog that is damaged
    CATALOG_NO_MESSAGE        // the catalog has no such message
} CatalogResult;

/**
 * Reads a message of an X/Open message catalog (what catopen() and catgets()
 * do), as the GNU C library's gencat writes them or as BSD's (macOS, musl).
 *
 * @param name    The catalog: a file name if it has a '/', otherwise a name
 *                that is looked for along NLSPATH.
 * @param set     The number of the set.
 * @param number  The number of the message.
 * @param message The message, allocated with malloc().
 */
CatalogResult readCatalogMessage(const char *name, int set, int number, char **message);

#endif
