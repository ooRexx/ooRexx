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
 * SysThread for the platforms that have no signals: sleeps that the host can
 * end.
 */

#include "SysThread.hpp"
#include <errno.h>
#include <stdint.h>
#include <time.h>

// WebAssembly has no signals: the host turns SIGINT, SIGTERM and SIGHUP into
// a HALT itself (orxWasmSignal(), SystemInterpreter.cpp; under Node,
// common/platform/node/node-pre.js).
// Natively such a signal also ends a nanosleep() with EINTR, so that SysSleep
// returns at once; here hostLongSleep() waits on this counter instead, and
// interruptSleeps() wakes every sleeper.
static volatile uint32_t sleepInterrupts = 0;

// milliseconds, for longSleep()
static double wasmNowMs()
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000.0 + now.tv_nsec / 1000000.0;
}

// wait until sleepInterrupts is no longer seen, or ms milliseconds
static void wasmSleepWait(uint32_t seen, double ms)
{
    // the interpreter never sleeps on a thread that may not block (the
    // browser's main thread): Emscripten runs it on a pthread
    __builtin_wasm_memory_atomic_wait32((int *)&sleepInterrupts, (int)seen, (int64_t)(ms * 1000000.0));
}

void SysThread::interruptSleeps()
{
    __atomic_add_fetch(&sleepInterrupts, 1, __ATOMIC_SEQ_CST);
    __builtin_wasm_memory_atomic_notify((int *)&sleepInterrupts, UINT32_MAX);
}


/**
 * longSleep() for these platforms.
 *
 * @param microseconds   The time to sleep.
 *
 * @return 0, or EINTR if interruptSleeps() ended the sleep.
 */
int SysThread::hostLongSleep(uint64_t microseconds)
{
    // ended early, with EINTR, by interruptSleeps() (see above)
    uint32_t seen = __atomic_load_n(&sleepInterrupts, __ATOMIC_SEQ_CST);
    double end = wasmNowMs() + microseconds / 1000.0;
    for (;;)
    {
        double left = end - wasmNowMs();
        if (left <= 0)
        {
            return 0;
        }
        wasmSleepWait(seen, left);
        if (__atomic_load_n(&sleepInterrupts, __ATOMIC_SEQ_CST) != seen)
        {
            return EINTR;
        }
    }
}
