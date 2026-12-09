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
 * SystemInterpreter for the platforms that run inside a host: what the
 * platform's code asks, answered by the host (SysWasmHost.hpp) when it has
 * an answer of its own.
 */

#ifndef SystemInterpreterHosted_Included
#define SystemInterpreterHosted_Included

#include <stddef.h>
#include <stdint.h>
#include <sys/time.h>

class FileNameBuffer;

// gettimeofday(), from the host's clock if it has a finer one
void hostTimeOfDay(struct timeval *tv);
// the nanoseconds since the epoch, likewise
int64_t hostNanosecondTicks();
// the name of an environment variable as the host's environment has it:
// name itself, or its copy in upper (in upper case) if the host's names are
// case-insensitive
const char *hostEnvironmentName(const char *name, FileNameBuffer &upper);
// the stack size of a new thread: the host's, or stackSize
size_t hostThreadStackSize(size_t stackSize);
// the interpreter has set its signal handlers: tell the host
void hostStartSignals();

#endif
