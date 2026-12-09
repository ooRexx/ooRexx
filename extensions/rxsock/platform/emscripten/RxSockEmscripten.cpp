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
 * Emscripten's socket syscalls never block: recv on a blocking socket
 * reports EAGAIN when nothing is there yet.  Restore blocking semantics: call
 * this after such an EAGAIN; it returns true when the caller should retry,
 * false when it should give up with errno set: non-blocking socket (EAGAIN
 * stays) or pending socket error (SO_ERROR).  deadline starts at -1 (no
 * timeout is kept yet).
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
    (void)deadline;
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
