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
 * The command shell of a Windows host, for the hosts that can run on one
 * (Node, a JVM): they give windowsHostShell() as their shell
 * (SystemCommandsHosted.hpp).
 */

#include "RexxCore.h"
#include "SystemCommandsHosted.hpp"
#include "Utilities.hpp"
#include <stdlib.h>
#include <string.h>

/**
 * The shell is cmd.exe, and commands go to it as with ooRexx for Windows,
 * whose initial environment is CMD.
 */
class WindowsShell : public HostShell
{
 public:
    const char *name() override { return "CMD"; }
    // a backslash separates directories
    bool isEscape(char c) override { return false; }
    // a bare CD shows the directory, as cmd.exe does: cmd.exe runs it
    bool runsBareCd() override { return true; }
    bool command(const char *environment, const char *command, char **argv,
                 char *shell, size_t shellSize, AutoFree &line, bool &verbatim) override;
};


/**
 * CMD (and "", COMMAND, SYSTEM) is cmd.exe, called as Node and ooRexx for
 * Windows call it, /d /s /c "command", with the command line passed on as
 * it is; other shells (BASH from Git for Windows, ...) are looked for in
 * PATH.
 */
bool WindowsShell::command(const char *environment, const char *command, char **argv,
                           char *shell, size_t shellSize, AutoFree &line, bool &verbatim)
{
    if (strlen(environment) == 0 ||
        Utilities::strCaselessCompare("cmd", environment) == 0 ||
        Utilities::strCaselessCompare("command", environment) == 0 ||
        Utilities::strCaselessCompare("system", environment) == 0)
    {
        const char *comspec = getenv("COMSPEC");
        line = (char *)malloc(strlen(command) + 3);
        if (line == NULL)
        {
            return false;
        }
        strcpy(line, "\"");
        strcat(line, command);
        strcat(line, "\"");
        argv[0] = (char *)(comspec != NULL ? comspec : "cmd.exe");
        argv[1] = (char *)"/d";
        argv[2] = (char *)"/s";
        argv[3] = (char *)"/c";
        argv[4] = line;
        argv[5] = NULL;
        verbatim = true;
        return true;
    }
    strncpy(shell, environment, shellSize - 1);
    shell[shellSize - 1] = '\0';
    Utilities::strlower(shell);
    argv[0] = (char *)shell;
    argv[1] = (char *)"-c";
    argv[2] = (char *)command;
    argv[3] = NULL;
    return true;
}


/**
 * The shell of a Windows host.
 */
HostShell *windowsHostShell()
{
    static WindowsShell windowsShell;
    return &windowsShell;
}
