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
 * External commands on the platforms that run inside a host: they run as
 * processes of the host, if it has any, and through the host's shell.
 */

#ifndef SystemCommandsHosted_Included
#define SystemCommandsHosted_Included

#include "oorexxapi.h"
#include "Utilities.hpp"

RexxObjectPtr hostCommandHandler(RexxExitContext *context, CSTRING commandString,
                                 char **argv, RexxIORedirectorContext *ioContext,
                                 bool verbatim);

/**
 * A host whose command shell is not a Unix shell (Windows: cmd.exe): what the
 * platform's code asks about it.
 */
class HostShell
{
 public:
    // the name of its address environment, the one a program starts in
    virtual const char *name() = 0;
    // is c the character that escapes the next one in a command's arguments?
    virtual bool isEscape(char c) = 0;
    // is a CD without a directory the shell's to run?
    virtual bool runsBareCd() = 0;
    /**
     * How a command is run in one of the ioCommandHandler environments.
     *
     * @param environment The environment name ("", COMMAND, SYSTEM, a shell).
     * @param command  The command.
     * @param argv     The program and its arguments, filled in here.
     * @param shell    Storage for a shell's name.
     * @param shellSize Its size.
     * @param line     Storage for a command line, allocated here.
     * @param verbatim Set to true if argv goes to the host as it is.
     *
     * @return false if it cannot be run (no memory).
     */
    virtual bool command(const char *environment, const char *command, char **argv,
                         char *shell, size_t shellSize, AutoFree &line, bool &verbatim) = 0;
    /**
     * Run a command in the interpreter's process, as the host's shell would
     * (cd, set...), if it is one of those.
     *
     * @param context  The exit context.
     * @param command  The command.
     * @param rc       The result (NULLOBJECT after a condition).
     *
     * @return true if it ran here, false if it goes to the shell.
     */
    virtual bool inProcess(RexxExitContext *context, const char *command, RexxObjectPtr &rc) = 0;
    // the RC of the FAILURE of a command that could not be started (a Unix
    // shell's 127); with such a shell, an exit status of 127 is an ERROR
    virtual int notStartedRc() = 0;
};

// a host that has such a shell defines this (weak), and gives it or NULL
HostShell *orxWasmShell() __attribute__((weak));
// the host's shell, or NULL: a Unix shell
HostShell *hostShell();
// the shell of a Windows host, for the hosts that can run on one
// (SystemCommandsWindowsHost.cpp)
HostShell *windowsHostShell();

#endif
