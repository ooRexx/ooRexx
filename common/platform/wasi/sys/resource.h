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
/* WASI compatibility: wasi-libc's struct rusage has only the CPU times. One with the
   fields ooRexx's Unix code reads (SysRexxUtil.cpp), the rest zero. */
#ifndef ORX_WASI_SYS_RESOURCE_H
#define ORX_WASI_SYS_RESOURCE_H
#include_next <sys/resource.h>
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif
struct orx_wasi_rusage
{
    struct timeval ru_utime, ru_stime;
    long ru_maxrss, ru_ixrss, ru_idrss, ru_isrss, ru_minflt, ru_majflt, ru_nswap, ru_inblock,
         ru_oublock, ru_msgsnd, ru_msgrcv, ru_nsignals, ru_nvcsw, ru_nivcsw;
};
static inline int orx_wasi_getrusage(int who, struct orx_wasi_rusage *usage)
{
    struct rusage times;
    int rc = getrusage(who, &times);
    memset(usage, 0, sizeof(*usage));
    if (rc == 0) { usage->ru_utime = times.ru_utime; usage->ru_stime = times.ru_stime; }
    return rc;
}
#define rusage orx_wasi_rusage
#define getrusage(who, usage) orx_wasi_getrusage(who, usage)
#ifdef __cplusplus
}
#endif
#endif
