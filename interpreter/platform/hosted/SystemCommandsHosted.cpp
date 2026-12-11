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
 * External commands on the platforms that run inside a host; see
 * SystemCommandsHosted.hpp.
 */

#include "RexxCore.h"
#include "SystemCommandsHosted.hpp"
#include "SysWasmHost.hpp"
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

// of the platform's SystemCommands.cpp
#define UNKNOWN_COMMAND 127
logical_t handleCommandInternally(RexxExitContext *context, char *cmd, RexxObjectPtr rc);
RexxObjectPtr ErrorFailure(RexxExitContext *context, CSTRING commandString);

/*
 * External commands in the WASM build: they run as processes of the host,
 * through the host functions of SysWasmHost.hpp.
 */

/**
 * Hand a collected OUTPUT/ERROR buffer to the redirection context.
 */
static void wasmCommandDeliver(RexxIORedirectorContext *ioContext, int which)
{
    int length = orxWasmCommandResultLength(which);
    if (length <= 0)
    {
        return;
    }
    char *buffer = (char *)malloc(length);
    if (buffer == NULL)
    {
        return;
    }
    orxWasmCommandResultCopy(which, buffer);
    if (which == 0)
    {
        ioContext->WriteOutputBuffer(buffer, length);
    }
    else
    {
        ioContext->WriteErrorBuffer(buffer, length);
    }
    free(buffer);
}

/**
 * The process part of a platform's ioCommandHandler (SystemCommands.cpp): the
 * command runs as a process of the host (SysWasmHost.hpp), if it has any.
 */
RexxObjectPtr hostCommandHandler(RexxExitContext *context, CSTRING commandString,
                                 char **argv, RexxIORedirectorContext *ioContext,
                                 bool verbatim)
{
    int flags = verbatim ? WASM_CMD_VERBATIM : 0;
    CSTRING inputBuffer = NULL;
    size_t inputLength = 0;

    if (ioContext->IsRedirectionRequested())
    {
        if (ioContext->IsInputRedirected())
        {
            flags |= WASM_CMD_INPUT;
            ioContext->ReadInputBuffer(&inputBuffer, &inputLength);
        }
        if (ioContext->IsOutputRedirected())
        {
            flags |= WASM_CMD_OUTPUT;
            if (ioContext->AreOutputAndErrorSameTarget())
            {
                flags |= WASM_CMD_SAME;
            }
        }
        if (ioContext->IsErrorRedirected() && !ioContext->AreOutputAndErrorSameTarget())
        {
            flags |= WASM_CMD_ERROR;
        }
    }
    else
    {
        // try to handle special commands like 'cd' or 'export' internally,
        // as the host's shell would
        RexxObjectPtr rc = NULLOBJECT;
        if (hostShell() != NULL ? hostShell()->inProcess(context, commandString, rc) :
                                  handleCommandInternally(context, (char *)commandString, rc))
        {
            return rc;
        }
    }

    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) == NULL)
    {
        cwd[0] = '\0';
    }

    int rc = orxWasmCommandRun == NULL ? WASM_CMD_NO_PROCESSES :
             orxWasmCommandRun(argv, getEnvironment(), cwd[0] != '\0' ? cwd : NULL,
                               inputBuffer, (int)inputLength, flags);
    if (rc == WASM_CMD_NO_PROCESSES)
    {
        return ErrorFailure(context, commandString);
    }

    if (flags & WASM_CMD_OUTPUT)
    {
        wasmCommandDeliver(ioContext, 0);
    }
    if (flags & WASM_CMD_ERROR)
    {
        wasmCommandDeliver(ioContext, 1);
    }

    // not started: FAILURE, with the RC of the host's shell (a Unix shell's
    // 127, which is also the status of a command it does not find)
    if (hostShell() != NULL && rc == WASM_CMD_NOT_STARTED)
    {
        context->RaiseCondition("FAILURE", context->String(commandString),
          NULLOBJECT, context->WholeNumberToObject(hostShell()->notStartedRc()));
        return NULLOBJECT;
    }
    // same mapping as the native code below
    if (rc == WASM_CMD_NOT_STARTED || (hostShell() == NULL && rc == UNKNOWN_COMMAND))
    {
        return ErrorFailure(context, commandString);
    }
    else if (rc != 0)
    {
        context->RaiseCondition("ERROR", context->String(commandString),
          NULL, context->WholeNumberToObject(rc));
        return NULLOBJECT;
    }
    return context->False();
}


/**
 * The host's shell, if it is not a Unix shell: asked once.
 *
 * @return The shell, or NULL.
 */
HostShell *hostShell()
{
    static HostShell *shell = orxWasmShell != NULL ? orxWasmShell() : NULL;
    return shell;
}
