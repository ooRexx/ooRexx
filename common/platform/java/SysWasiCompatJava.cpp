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
/* The JVM host's answers to the weak functions of common/platform/wasi/
   SysWasiCompat.cpp: the initial directory and local time. */
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

extern "C"
{
/* WASI starts every program in "/": start it where the launcher says it was run (PWD,
   as WASI knows it: on a Windows host /c/dir, which is not a name of Windows', so it is
   not left in the environment there). */
int orx_wasi_chdir_wasi(const char *);
int orx_wasi_windows(void);
void orx_wasi_initial_directory(void)
{
    const char *pwd = getenv("PWD");
    if (pwd != NULL && pwd[0] == '/') (void)orx_wasi_chdir_wasi(pwd);
    if (orx_wasi_windows()) unsetenv("PWD");
}

/* Local time: wasi-libc has no time zones (its localtime() is gmtime()), so the
   zone comes from the launcher (host/.../TimeZones.java), which reads TZ as the
   C library does natively, the JVM's default zone when it is unset. These replace
   wasi-libc's localtime, localtime_r, mktime, tzset and tzname: TIME(), DATE(),
   the streams' and RexxUtil's file times, everything that asks for local time. */
#define RXJ_IMPORT(name) __attribute__((import_module("rexxjvm"), import_name(#name)))
RXJ_IMPORT(tz_offset)
int64_t rxj_tz_offset(int64_t seconds, const char *tz);
RXJ_IMPORT(tz_name)
int rxj_tz_name(const char *tz, int daylight, char *buf, int size);

static char orx_tz_names[2][64] = { "UTC", "UTC" };
char *tzname[2] = { orx_tz_names[0], orx_tz_names[1] };

void tzset(void)
{
    const char *tz = getenv("TZ");
    for (int i = 0; i < 2; i++)
        if (!rxj_tz_name(tz, i, orx_tz_names[i], sizeof(orx_tz_names[i])))
            strcpy(orx_tz_names[i], "UTC");
}

/* the offset east of UTC at t, in seconds, and whether DST is in effect then */
static long orx_tz_at(time_t t, int *dst)
{
    int64_t r = rxj_tz_offset((int64_t)t, getenv("TZ"));
    *dst = (int)(r & 1);
    return (long)(r >> 1);   /* r = offset * 2 + dst, the offset may be negative */
}

struct tm *localtime_r(const time_t *t, struct tm *tm)
{
    int dst;
    long offset = orx_tz_at(*t, &dst);
    time_t local = *t + offset;
    if (gmtime_r(&local, tm) == NULL) return NULL;
    tm->tm_isdst = dst;
    /* tm_gmtoff (wasi-libc's __tm_gmtoff), as natively: with HAVE_TM_GMTOFF,
       which CMake finds in wasi-libc's struct tm, TIME('O') reads it */
    tm->__tm_gmtoff = (int)offset;
    return tm;
}

struct tm *localtime(const time_t *t)
{
    static _Thread_local struct tm tm;
    return localtime_r(t, &tm);
}

/* days from 1970-01-01 to y-m-d of the proleptic Gregorian calendar (m 1..12) */
static int64_t orx_days(int64_t y, int64_t m, int64_t d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* the fields as if they were UTC, normalized as mktime() does (any may be out of range) */
static int64_t orx_fields_seconds(const struct tm *tm)
{
    int64_t mon = tm->tm_mon, y = (int64_t)tm->tm_year + 1900 + mon / 12;
    mon %= 12;
    if (mon < 0) { mon += 12; y--; }
    return orx_days(y, mon + 1, 1) * 86400 + ((int64_t)tm->tm_mday - 1) * 86400
         + (int64_t)tm->tm_hour * 3600 + (int64_t)tm->tm_min * 60 + tm->tm_sec;
}

time_t mktime(struct tm *tm)
{
    int64_t local = orx_fields_seconds(tm);
    /* the offsets a day before and after: the two candidates around a transition */
    int d0, d1, dst;
    long o0 = orx_tz_at((time_t)(local - 86400), &d0);
    long o1 = orx_tz_at((time_t)(local + 86400), &d1);
    time_t t0 = (time_t)(local - o0), t1 = (time_t)(local - o1), t;
    int ok0 = orx_tz_at(t0, &dst) == o0, ok1 = orx_tz_at(t1, &dst) == o1;
    if (ok0 && ok1 && t0 != t1)       /* repeated hour: tm_isdst chooses, else standard time, as glibc */
        t = tm->tm_isdst > 0 ? (d0 ? t0 : t1) : (d0 ? t1 : t0);
    else if (ok0 || ok1)
        t = ok0 ? t0 : t1;
    else                              /* skipped hour: as glibc, the time after the gap */
        t = t0;
    if (localtime_r(&t, tm) == NULL) return (time_t)-1;
    return t;
}

} // extern "C"
