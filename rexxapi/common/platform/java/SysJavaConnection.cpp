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
 * WASI: connections to the shared Rexx API server; see SysJavaConnection.hpp.
 */

#include "SysJavaConnection.hpp"
#include "APIServer.hpp"
#include "oorexxapi.h"
#include <stdio.h>
#include <string.h>

/**
 * The server's name for this interpreter version (as rxapi's socket name
 * carries none, versions that speak another protocol would meet: the name
 * keeps them apart).
 */
const char *SysJavaConnection::serviceName()
{
    static char name[64] = "";
    if (name[0] == '\0')
    {
        snprintf(name, sizeof(name), "rxapi-%d.%d.%d-%d", ORX_VER, ORX_REL, ORX_MOD, REXXAPI_VERSION);
    }
    return name;
}


bool SysJavaConnection::connect()
{
    handle = orxWasiApiConnect(serviceName());
    errcode = handle < 0 ? CSERROR_OPEN_FAILED : CSERROR_OK;
    return handle >= 0;
}


bool SysJavaConnection::read(void *buf, size_t bufsize, size_t *bytesread)
{
    long actual = handle < 0 ? -1 : orxWasiApiRead(handle, buf, bufsize);
    if (actual < 0)
    {
        errcode = CSERROR_IO_FAILED;
        return false;
    }
    *bytesread = (size_t)actual;
    errcode = CSERROR_OK;
    return true;
}


bool SysJavaConnection::write(void *buf, size_t bufsize, size_t *byteswritten)
{
    long actual = handle < 0 ? -1 : orxWasiApiWrite(handle, buf, bufsize);
    if (actual < 0)
    {
        errcode = CSERROR_IO_FAILED;
        return false;
    }
    *byteswritten = (size_t)actual;
    errcode = CSERROR_OK;
    return true;
}


bool SysJavaConnection::write(void *buf, size_t bufsize, void *buf2, size_t buf2size, size_t *byteswritten)
{
    size_t first = 0, second = 0;
    if (!write(buf, bufsize, &first))
    {
        return false;
    }
    if (buf2size > 0 && !write(buf2, buf2size, &second))
    {
        return false;
    }
    *byteswritten = first + second;
    return true;
}


bool SysJavaConnection::disconnect()
{
    if (handle >= 0)
    {
        orxWasiApiClose(handle);
        handle = -1;
    }
    return true;
}


bool SysJavaServerConnectionManager::bind()
{
    handle = orxWasiApiListen(SysJavaConnection::serviceName());
    errcode = handle < 0 ? CSERROR_OPEN_FAILED : CSERROR_OK;
    return handle >= 0;
}


ApiConnection *SysJavaServerConnectionManager::acceptConnection()
{
    int client = handle < 0 ? -1 : orxWasiApiAccept(handle);
    if (client < 0)
    {
        errcode = CSERROR_IO_FAILED;
        return NULL;
    }
    errcode = CSERROR_OK;
    return new SysJavaConnection(client);
}


bool SysJavaServerConnectionManager::disconnect()
{
    if (handle >= 0)
    {
        orxWasiApiClose(handle);
        handle = -1;
    }
    return true;
}


/**
 * rexx --orx-wasm-rxapi (RexxTools.cpp): the daemon (APIService.cpp's main, over the host's
 * connections).  Returns at once, with 1, if another daemon already serves.
 */
int orxWasmRxapiMain()
{
    SysJavaServerConnectionManager *c = new SysJavaServerConnectionManager();
    if (!c->bind())
    {
        delete c;
        return 1;
    }
    APIServer *server = new APIServer();
    server->initServer(c);
    server->listenForConnections();
    server->terminateServer();
    return 0;
}

#include "SysHostApiDaemon.hpp"
#include <stdlib.h>
#include <strings.h>

/**
 * The daemon for platform/hosted (SysLocalAPIManagerHosted.cpp): `rexx
 * --orx-wasm-rxapi`, launched detached by the host and reached over the
 * host's connections.  Not available if the host cannot give connections or
 * with ORX_WASM_RXAPI=inprocess.
 */
class JavaApiDaemon : public HostApiDaemon
{
 public:
    bool available() override
    {
        static int shared = -1;
        if (shared < 0)
        {
            const char *mode = getenv("ORX_WASM_RXAPI");
            shared = (mode == NULL || strcasecmp(mode, "inprocess") != 0) && orxWasiApiAvailable() ? 1 : 0;
        }
        return shared == 1;
    }

    bool start() override
    {
        return orxWasiApiStartServer() == 0;
    }

    ApiConnection *connect() override
    {
        SysJavaConnection *connection = new SysJavaConnection();
        if (!connection->connect())
        {
            delete connection;
            return NULL;
        }
        return connection;
    }

    void trace(const char *what) override { }

    // the daemon is a JVM: it needs longer than rxapi to start
    int connectTries(int tries) override { return 1000; }
};

HostApiDaemon *orxWasmApiDaemon()
{
    static JavaApiDaemon daemon;
    return &daemon;
}
