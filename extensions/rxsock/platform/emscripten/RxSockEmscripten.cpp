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
 * rxsock over the sockets of the Emscripten runtime (RxSockEmscripten.hpp).
 */

#include "RxSockEmscripten.hpp"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <string.h>
#include <unistd.h>
#include <emscripten.h>

// The interpreter runs on a worker thread (-sPROXY_TO_PTHREAD), where blocking
// is legal; socket syscalls are proxied to the main thread, whose event loop
// stays free to deliver WebSocket events.  So a plain sleep is enough to wait
// for readiness: no Asyncify needed.
static inline void wasmSocketYield() { usleep(1000); }


/**
 * Emscripten starts the WebSocket asynchronously and reports the connect
 * syscall as successful immediately.  Preserve blocking socket semantics by
 * yielding until it becomes writable, then checking SO_ERROR; a non-blocking
 * socket answers EINPROGRESS, as natively.
 */
int wasmConnectWait(int sock, int rc)
{
    if (rc != 0)
    {
        return rc;
    }
    int socketFlags = fcntl(sock, F_GETFL, 0);
    if (socketFlags >= 0 && (socketFlags & O_NONBLOCK) != 0)
    {
        errno = EINPROGRESS;
        return -1;
    }
    for (;;)
    {
        // WebSocket failures can set SO_ERROR without making the
        // synthetic socket writable, so inspect it on every turn.
        int socketError = 0;
        socklen_t errorLength = sizeof(socketError);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &socketError, &errorLength) == 0 && socketError != 0)
        {
            errno = socketError;
            return -1;
        }

        fd_set writes;
        FD_ZERO(&writes);
        FD_SET(sock, &writes);
        struct timeval now = { 0, 0 };
        int ready = select(sock + 1, NULL, &writes, NULL, &now);
        if (ready > 0 && FD_ISSET(sock, &writes))
        {
            // A writable connecting socket represents either OPEN or
            // a failed connection. Re-check SO_ERROR for the latter.
            socketError = 0;
            errorLength = sizeof(socketError);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &socketError, &errorLength) == 0 && socketError != 0)
            {
                errno = socketError;
                return -1;
            }
            return 0;
        }
        wasmSocketYield();
    }
}


/**
 * Emscripten's socket syscalls never block: accept/recv/recvfrom on a
 * blocking socket report EAGAIN when nothing is there yet.  Restore blocking
 * semantics: call this after such an EAGAIN; it returns true when the caller
 * should retry, false when it should give up with errno set: non-blocking
 * socket (EAGAIN stays), pending socket error (SO_ERROR), or the socket's
 * SO_RCVTIMEO elapsed (EAGAIN, as natively).  deadline starts at -1.
 */
bool wasmBlockingRetry(int sock, double &deadline)
{
    if (errno != EAGAIN && errno != EWOULDBLOCK)
    {
        return false;
    }
    int socketFlags = fcntl(sock, F_GETFL, 0);
    if (socketFlags >= 0 && (socketFlags & O_NONBLOCK) != 0)
    {
        return false;
    }
    int socketError = 0;
    socklen_t errorLength = sizeof(socketError);
    if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &socketError, &errorLength) == 0 && socketError != 0)
    {
        errno = socketError;
        return false;
    }
    double now = emscripten_get_now();
    if (deadline < 0)
    {
        deadline = 0;                  // no timeout
        struct timeval tv = { 0, 0 };
        socklen_t tvLength = sizeof(tv);
        if (getsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, &tvLength) == 0 && (tv.tv_sec != 0 || tv.tv_usec != 0))
        {
            deadline = now + (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
        }
    }
    else if (deadline > 0 && now >= deadline)
    {
        errno = EAGAIN;
        return false;
    }
    wasmSocketYield();
    return true;
}


/**
 * Browser WebSocket readiness is delivered asynchronously.  Emscripten's
 * select/poll cannot block the JS event loop with a non-zero timeout, so
 * perform zero-time polls and cooperatively yield between them.
 */
int wasmSelect(int nfds, fd_set *reads, fd_set *writes, fd_set *errors, struct timeval *timeout)
{
    fd_set r, w, e;                    // what to wait for: select() changes the sets
    FD_ZERO(&r);
    FD_ZERO(&w);
    FD_ZERO(&e);
    if (reads != NULL) r = *reads;
    if (writes != NULL) w = *writes;
    if (errors != NULL) e = *errors;
    double deadline = -1.0;
    bool once = false;
    if (timeout != NULL)
    {
        deadline = emscripten_get_now() + (double)timeout->tv_sec * 1000.0 + (double)timeout->tv_usec / 1000.0;
        once = timeout->tv_sec <= 0 && timeout->tv_usec <= 0;
    }
    for (;;)
    {
        if (reads != NULL) *reads = r;
        if (writes != NULL) *writes = w;
        if (errors != NULL) *errors = e;

        struct timeval pollNow = { 0, 0 };
        int rc = select(nfds, reads, writes, errors, &pollNow);
        if (rc != 0)
        {
            return rc;
        }
        if (timeout != NULL && (once || emscripten_get_now() >= deadline))
        {
            return rc;
        }
        wasmSocketYield();
    }
}


// Name resolution.  Emscripten's resolver is a fake (synthetic 172.29.x.y
// addresses that only its WebSocket emulation understands, lookups never
// fail, no reverse names, host name "emscripten").  With real sockets under
// Node, orxNodeResolve (node-resolve.js) asks the host instead; elsewhere it
// returns -2 and the libc functions are used.  Results live in static
// storage, like the libc functions they replace.

extern "C" int orxNodeResolve(int mode, const char *arg, char *out, int outLen);

#define WASM_MAX_ADDRS 16
static char            wasmHostText[1024];
static char           *wasmHostAliases[1];
static struct in_addr  wasmHostAddrs[WASM_MAX_ADDRS];
static char           *wasmHostAddrList[WASM_MAX_ADDRS + 1];
static struct hostent  wasmHostEnt;

// builds wasmHostEnt from orxNodeResolve's "name\naddr\naddr..." text
static struct hostent *wasmHostEntFromText()
{
    char *next = strchr(wasmHostText, '\n');
    int count = 0;
    while (next != NULL && count < WASM_MAX_ADDRS)
    {
        *next++ = '\0';
        char *addr = next;
        next = strchr(addr, '\n');
        if (next != NULL)
        {
            *next = '\0';
        }
        if (inet_aton(addr, &wasmHostAddrs[count]))
        {
            wasmHostAddrList[count] = (char *)&wasmHostAddrs[count];
            count++;
        }
        if (next != NULL)
        {
            *next = '\n';              // restore the separator for the loop
        }
    }
    if (count == 0)
    {
        h_errno = HOST_NOT_FOUND;
        return NULL;
    }
    wasmHostAddrList[count] = NULL;
    wasmHostAliases[0] = NULL;
    wasmHostEnt.h_name = wasmHostText;
    wasmHostEnt.h_aliases = wasmHostAliases;
    wasmHostEnt.h_addrtype = AF_INET;
    wasmHostEnt.h_length = sizeof(struct in_addr);
    wasmHostEnt.h_addr_list = wasmHostAddrList;
    return &wasmHostEnt;
}

struct hostent *wasmGetHostByName(const char *name)
{
    int rc = orxNodeResolve(0, name, wasmHostText, sizeof(wasmHostText));
    if (rc == -2)
    {
        return gethostbyname(name);
    }
    if (rc < 0)
    {
        h_errno = HOST_NOT_FOUND;
        return NULL;
    }
    return wasmHostEntFromText();
}

struct hostent *wasmGetHostByAddr(const void *addr, socklen_t len, int type)
{
    if (type != AF_INET || len != sizeof(struct in_addr))
    {
        return gethostbyaddr(addr, len, type);
    }
    char addrText[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, addr, addrText, sizeof(addrText));
    int rc = orxNodeResolve(1, addrText, wasmHostText, sizeof(wasmHostText));
    if (rc == -2)
    {
        return gethostbyaddr(addr, len, type);
    }
    if (rc < 0)
    {
        h_errno = HOST_NOT_FOUND;
        return NULL;
    }
    return wasmHostEntFromText();
}

int wasmGetHostName(char *name, size_t len)
{
    if (orxNodeResolve(2, NULL, name, (int)len) < 0)
    {
        return gethostname(name, len);
    }
    return 0;
}

int wasmGetHostId(char *addr, size_t len)
{
    return orxNodeResolve(3, NULL, addr, (int)len);
}
