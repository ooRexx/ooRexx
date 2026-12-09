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
 * The RexxAPI server (queues, registrations, macrospace) on the platforms
 * that run inside a host is linked in.  A host on which it can also run as a
 * daemon that the host's processes share answers for it here.
 */

#ifndef SysHostApiDaemon_Included
#define SysHostApiDaemon_Included

#include "CSStream.hpp"

class HostApiDaemon
{
 public:
    // can a daemon run here?
    virtual bool available() = 0;
    // launch it; false if it cannot be launched
    virtual bool start() = 0;
    // a connection to it, or NULL if it cannot be reached
    virtual ApiConnection *connect() = 0;
    // note an event in the daemon's trace, if it has one
    virtual void trace(const char *what) = 0;
    // how many times to try to connect once it has been started, 10 ms
    // apart (tries: what native rxapi is given)
    virtual int connectTries(int tries) { return tries; }
};

// a host that may have such a daemon defines this (weak)
HostApiDaemon *orxWasmApiDaemon() __attribute__((weak));

#endif
