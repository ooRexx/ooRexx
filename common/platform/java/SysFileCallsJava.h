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
/* The JVM host's file system calls (SysFileCallsJava.cpp), included in every
   translation unit (-include, wasm-wasi.cmake) after common/platform/wasi/
   SysWasiCompat.h.  The host's own sources (ORX_WASI_FS_IMPLEMENTATION)
   keep the calls as they are. */
#ifndef SysFileCallsJava_Included
#define SysFileCallsJava_Included

/* File system calls done by the launcher instead of WASI (SysFileCallsJava.cpp says
   why). The system headers come first, so that their declarations keep their
   names and only the calls after this point are redirected; their include
   guards keep later inclusions from declaring them again. */
#include <stdio.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/time.h>
#ifdef __cplusplus
extern "C" {
#endif
int orx_wasi_stat(const char *__restrict, struct stat *__restrict);
int orx_wasi_lstat(const char *__restrict, struct stat *__restrict);
int orx_wasi_fstat(int, struct stat *);
int orx_wasi_access(const char *, int);
int orx_wasi_chmod(const char *, mode_t);
int orx_wasi_rename(const char *, const char *);
int orx_wasi_utimes(const char *, const struct timeval [2]);
int orx_wasi_utime(const char *, const struct utimbuf *);
int orx_wasi_chdir(const char *);
int orx_wasi_symlink(const char *, const char *);
int orx_wasi_isatty(int);
int orx_wasi_mkdir(const char *, mode_t);
int orx_wasi_rmdir(const char *);
int orx_wasi_unlink(const char *);
char *orx_wasi_getcwd(char *, size_t);
char *orx_wasi_realpath(const char *__restrict, char *__restrict);
#ifdef __cplusplus
}
#endif
#ifndef ORX_WASI_FS_IMPLEMENTATION
/* function-like: "struct stat" is left alone; stat64, lstat64 and fstat64 are
   this libc's macros for stat, lstat and fstat (_GNU_SOURCE), so they are redirected too */
#define stat(p, b)    orx_wasi_stat(p, b)
#define lstat(p, b)   orx_wasi_lstat(p, b)
#define fstat(f, b)   orx_wasi_fstat(f, b)
#define access(p, m)  orx_wasi_access(p, m)
#define chmod(p, m)   orx_wasi_chmod(p, m)
#define rename(f, t)  orx_wasi_rename(f, t)
#define utimes(p, t)  orx_wasi_utimes(p, t)
#define utime(p, t)   orx_wasi_utime(p, t)
#define chdir(p)      orx_wasi_chdir(p)
#define symlink(t, l) orx_wasi_symlink(t, l)
/* WASI takes the streams of the JVM for terminals, whatever they are */
#define isatty(f)     orx_wasi_isatty(f)
/* nor has it modes for what it creates */
#define mkdir(p, m)   orx_wasi_mkdir(p, m)
/* on a Windows host, what is in use cannot be removed */
#define rmdir(p)      orx_wasi_rmdir(p)
#define unlink(p)     orx_wasi_unlink(p)
/* on a Windows host, the interpreter's names (C:\dir), not WASI's (/c/dir) */
#define getcwd(b, s)  orx_wasi_getcwd(b, s)
#define realpath(p, r) orx_wasi_realpath(p, r)
#endif
#endif
