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
 * The clock of the Emscripten runtime, under Node and in a browser.
 */

#include "SysWasmHost.hpp"
#include <emscripten.h>
#include <stdint.h>

// Emscripten's wall clock (gettimeofday(), CLOCK_REALTIME) is Date.now(): whole
// milliseconds, so the microseconds of TIME('L') were always 000 and anything
// shorter than a millisecond (TIME('E'), SysSleep) measured as 0.  The same
// wall clock with sub-millisecond resolution (as fine as the JS engine allows)
// is performance.timeOrigin + performance.now(), in Node and in browsers, on
// every thread.
EM_JS(double, wasmRealtimeMs, (), {
    return performance.timeOrigin + performance.now();
});


/**
 * The host function for the wall clock (SysWasmHost.hpp).
 */
extern "C" void orxWasmRealtime(long long *seconds, long long *nanoseconds)
{
    double ms = wasmRealtimeMs();
    double s = ms / 1000;
    *seconds = (long long)s;
    int64_t ns = (int64_t)((ms - (double)*seconds * 1000) * 1000000);
    *nanoseconds = ns < 0 ? 0 : (ns > 999999999 ? 999999999 : ns);
}
