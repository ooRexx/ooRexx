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
/* WASI compatibility, included in every translation unit of the WASI build
   (-include, cmake/wasm-wasi.cmake): what WASI preview 1 and wasi-libc lack
   and ooRexx's Unix code uses.  The other headers of this directory stand in
   for the system headers that wasi-libc does not have, or has in part. */
#ifndef SysWasiCompat_Included
#define SysWasiCompat_Included
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
/* one user and one group: the process's */
static inline uid_t getuid(void) { return 0; }
static inline uid_t geteuid(void) { return 0; }
static inline gid_t getgid(void) { return 0; }
static inline gid_t getegid(void) { return 0; }
/* SysWasiCompat.cpp: 1, unless the host gives the real one (a strong
   definition); the shared Rexx API server keys sessions by process id */
pid_t getppid(void);
/* no process tree, no priorities, no fork in WASI preview 1.  SysWasiCompat.cpp:
   they fail with ENOSYS, unless the host tells (strong definitions) */
pid_t getpgid(pid_t p);
#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2
int getpriority(int which, unsigned int who);
int setpriority(int which, unsigned int who, int priority);
pid_t fork(void);
/* no sessions, users or groups to change, signals to send, owners or roots
   in WASI preview 1 (rxunixsys calls them): they fail as unsupported */
#include <errno.h>
static inline pid_t getpgrp(void) { return 1; }
static inline pid_t getsid(pid_t p) { (void)p; return 1; }
static inline pid_t setsid(void) { errno = ENOSYS; return -1; }
static inline int setpgid(pid_t p, pid_t g) { (void)p; (void)g; errno = ENOSYS; return -1; }
static inline pid_t setpgrp(void) { errno = ENOSYS; return -1; }
static inline int setuid(uid_t u) { (void)u; errno = ENOSYS; return -1; }
static inline int seteuid(uid_t u) { (void)u; errno = ENOSYS; return -1; }
static inline int setgid(gid_t g) { (void)g; errno = ENOSYS; return -1; }
static inline int setegid(gid_t g) { (void)g; errno = ENOSYS; return -1; }
static inline int setgroups(size_t n, const gid_t *l) { (void)n; (void)l; errno = ENOSYS; return -1; }
static inline int kill(pid_t p, int s) { (void)p; (void)s; errno = ENOSYS; return -1; }
static inline int chown(const char *f, uid_t u, gid_t g) { (void)f; (void)u; (void)g; errno = ENOSYS; return -1; }
static inline int lchown(const char *f, uid_t u, gid_t g) { (void)f; (void)u; (void)g; errno = ENOSYS; return -1; }
static inline int chroot(const char *d) { (void)d; errno = ENOSYS; return -1; }
/* SysWasiCompat.cpp: umask only remembered (no permission bits are applied at
   creation, but by a host), from the process's if the host tells it; tzset and tzname for UTC, wasi-libc's only zone, unless the host
   gives local time (strong definitions, with localtime and mktime) */
mode_t umask(mode_t m);
mode_t orx_wasi_current_umask(void);
void tzset(void);
extern char *tzname[2];
#ifdef __cplusplus
}
/* libc++ declares std::abs(long) and std::exception_ptr only in these */
#include <cstdlib>
#include <cmath>
#include <exception>
#endif
#endif
