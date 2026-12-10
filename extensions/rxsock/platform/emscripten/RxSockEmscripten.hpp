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
 * rxsock over the sockets of the Emscripten runtime: a WebSocket emulation
 * in the browser, the host's sockets under Node (-sNODERAWSOCKETS).
 * Emscripten's socket calls never block, so the blocking semantics of
 * connect, accept, recv, recvfrom and select are restored here by polling: the
 * interpreter runs on a worker thread (-sPROXY_TO_PTHREAD), where waiting is
 * legal, and socket calls are proxied to the main thread, whose event loop
 * stays free to deliver the socket events.  Name resolution asks the host
 * (orxNodeResolve, node-resolve.js).
 */
#ifndef Included_RxSockEmscripten
#define Included_RxSockEmscripten

#include <stddef.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netdb.h>

// after connect(): a blocking socket waits until the connection is made or
// fails; returns connect's result, with errno set when it is -1
int wasmConnectWait(int sock, int rc);
// after a call that failed (accept, recv, recvfrom): true if the caller should
// retry, false if it should give up with errno set; deadline starts at -1
bool wasmBlockingRetry(int sock, double &deadline);
// select(), waiting for as long as timeout says (NULL: for ever)
int wasmSelect(int nfds, fd_set *reads, fd_set *writes, fd_set *errors, struct timeval *timeout);

// gethostbyname(), gethostbyaddr(), gethostname() through the host's resolver
struct hostent *wasmGetHostByName(const char *name);
struct hostent *wasmGetHostByAddr(const void *addr, socklen_t len, int type);
int wasmGetHostName(char *name, size_t len);
// the first non-loopback IPv4 address of the host's interfaces (SockGetHostId):
// its length, -1 if there is none, -2 if the host cannot tell
int wasmGetHostId(char *addr, size_t len);

#endif
