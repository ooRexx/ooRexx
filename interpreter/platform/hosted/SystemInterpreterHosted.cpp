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
 * SystemInterpreter for the platforms that run inside a host: what the host
 * calls, and what the platform's code asks of it.
 */

#include "RexxCore.h"
#include "SystemInterpreter.hpp"
#include "SystemInterpreterHosted.hpp"
#include "Interpreter.hpp"
#include "GlobalNames.hpp"
#include "FileNameBuffer.hpp"
#include "Utilities.hpp"
#include "SysProcess.hpp"
#include "SysThread.hpp"
#include "SysWasmHost.hpp"
#include <signal.h>
#include <time.h>

/**
 * WebAssembly has no signals.  The host catches SIGINT, SIGTERM and SIGHUP
 * (under Node, common/platform/node/node-pre.js, on the JavaScript main thread) and calls this,
 * which does what signalHandler() does natively: a HALT in every running
 * activity; and a sleep ends early (EINTR), as nanosleep() would.
 *
 * @param sig    The signal number (SIGINT, SIGTERM or SIGHUP).
 *
 * @return 1 if the HALT was posted, 0 if one is still pending (not yet seen
 *         by the program), as Interpreter::haltAllActivities().
 */
extern "C" ORX_WASM_EXPORT(orxWasmSignal) int orxWasmSignal(int sig)
{
    RexxString *name = sig == SIGTERM ? GlobalNames::SIGTERM_STRING :
                       sig == SIGHUP ? GlobalNames::SIGHUP_STRING : GlobalNames::SIGINT_STRING;
    bool posted = Interpreter::haltAllActivities(name);
    // (on some hosts a signal does not end a sleep: Ctrl-C on Windows)
    if (orxWasmSignalEndsSleeps == NULL || orxWasmSignalEndsSleeps())
    {
        SysThread::interruptSleeps();
    }
    return posted ? 1 : 0;
}


/**
 * gettimeofday() for the platform's code: the host's clock (SysWasmHost.hpp)
 * if it has a finer one than the C library's.
 */
void hostTimeOfDay(struct timeval *tv)
{
    if (orxWasmRealtime != NULL)
    {
        long long seconds;
        long long nanoseconds;
        orxWasmRealtime(&seconds, &nanoseconds);
        tv->tv_sec = (time_t)seconds;
        tv->tv_usec = (suseconds_t)(nanoseconds / 1000);
        return;
    }
    gettimeofday(tv, NULL);
}


/**
 * The nanoseconds since the epoch, from the same clock.
 */
int64_t hostNanosecondTicks()
{
    if (orxWasmRealtime != NULL)
    {
        long long seconds;
        long long nanoseconds;
        orxWasmRealtime(&seconds, &nanoseconds);
        return (int64_t)seconds * 1000000000 + nanoseconds;
    }
    struct timespec time;
    clock_gettime(CLOCK_REALTIME, &time);
    return (int64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}


/**
 * The name of an environment variable as the host's environment has it.
 *
 * @param name   The name a program gives.
 * @param upper  A buffer for the name in upper case.
 *
 * @return name, or upper if the host's names are case-insensitive.
 */
const char *hostEnvironmentName(const char *name, FileNameBuffer &upper)
{
    if (orxWasmEnvironmentCaseless == NULL || !orxWasmEnvironmentCaseless())
    {
        return name;
    }
    upper = name;
    Utilities::strupper(upper);
    return upper;
}


/**
 * The stack size of a new thread (SysActivity::create()).
 *
 * @param stackSize The size the interpreter asks for.
 *
 * @return The host's answer, or stackSize.
 */
size_t hostThreadStackSize(size_t stackSize)
{
    return orxWasmThreadStackSize != NULL ? orxWasmThreadStackSize(stackSize) : stackSize;
}


/**
 * The interpreter has set its signal handlers (startInterpreter()): a host
 * that sends its signals itself may start now.
 */
void hostStartSignals()
{
    if (orxWasmStartSignals != NULL)
    {
        orxWasmStartSignals();
    }
}
