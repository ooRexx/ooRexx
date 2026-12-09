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
 * SysLocalAPIManager for the platforms that run inside a host: the server is
 * the host's daemon (SysHostApiDaemon.hpp), if it has one and it can be
 * reached, or else the one linked in (SysLoopbackConnection.hpp).
 */

#include "LocalAPIManager.hpp"
#include "SysLocalAPIManager.hpp"
#include "SysLoopbackConnection.hpp"
#include "SysHostApiDaemon.hpp"

// use the server linked in instead of the host's daemon (there is none,
// ORX_WASM_RXAPI=inprocess, or the daemon could not be started or reached)
bool SysLocalAPIManager::useInProcessServer = false;

// the host's daemon, or NULL
static HostApiDaemon *hostDaemon()
{
    static HostApiDaemon *daemon = orxWasmApiDaemon != NULL ? orxWasmApiDaemon() : NULL;
    return daemon;
}


/**
 * Give up on the daemon and switch to the server linked in.
 *
 * @return true if this is a change (the caller can retry the connection).
 */
bool SysLocalAPIManager::fallBackToInProcessServer()
{
    if (useInProcessServer)
    {
        return false;
    }
    if (hostDaemon() != NULL)
    {
        hostDaemon()->trace("fallback to the in-process server");
    }
    useInProcessServer = true;
    return true;
}


/**
 * How many times to try to connect to the daemon once it has been started.
 *
 * @param tries  What native rxapi is given.
 *
 * @return What the host's daemon asks for, or tries.
 */
int SysLocalAPIManager::hostConnectTries(int tries)
{
    return hostDaemon() != NULL ? hostDaemon()->connectTries(tries) : tries;
}


/**
 * startServerProcess() here: launch the host's daemon (under Node, `rexx.js
 * --orx-wasm-rxapi` detached); where there cannot be one, or if that fails,
 * use the server linked in.
 */
void SysLocalAPIManager::hostStartServer()
{
    if (hostDaemon() == NULL)
    {
        throw new ServiceException(API_FAILURE, "rxapi service is unavailable in the WASM profile");
    }
    if (useInProcessServer || !hostDaemon()->available() || !hostDaemon()->start())
    {
        useInProcessServer = true;
    }
}


/**
 * newClientConnection() here.
 *
 * @return A connection to the host's daemon or to the server linked in.
 */
ApiConnection *SysLocalAPIManager::hostNewClientConnection()
{
    if (hostDaemon() == NULL || useInProcessServer || !hostDaemon()->available())
    {
        // no daemon (a browser, or the fallback): the server linked in
        return new SysLoopbackConnection();
    }
    ApiConnection *connection = hostDaemon()->connect();
    if (connection == NULL)
    {
        throw new ServiceException(CONNECTION_FAILURE, "Failure connecting to rxapi server");
    }
    return connection;
}
