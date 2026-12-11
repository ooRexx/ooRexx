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
#include "SystemInterpreterHosted.hpp"     // hostEnvironmentName()
#include "FileNameBuffer.hpp"
#include "SysFile.hpp"                     // HOST_ERRNO
#include "Utilities.hpp"
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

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
    bool inProcess(RexxExitContext *context, const char *command, RexxObjectPtr &rc) override;
    // cmd.exe's status for a command it does not know, as natively
    int notStartedRc() override { return 1; }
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
/**
 * value with each %name% of a variable that is set replaced by its value;
 * anything else is left as it is (ExpandEnvironmentStrings(), which native
 * ooRexx's SET uses).
 *
 * @return A copy (malloc), or NULL if there is no memory.
 */
static char *expandVariables(const char *value)
{
    size_t size = strlen(value) + 1;
    size_t used = 0;
    char *result = (char *)malloc(size);
    if (result == NULL)
    {
        return NULL;
    }
    const char *p = value;
    while (*p != '\0')
    {
        const char *text = p;
        size_t length = 1;
        const char *close = *p == '%' ? strchr(p + 1, '%') : NULL;
        AutoFree name;
        const char *found = NULL;
        if (close != NULL && close > p + 1)
        {
            name = (char *)malloc(close - p);
            if (name == NULL)
            {
                free(result);
                return NULL;
            }
            memcpy(name, p + 1, close - p - 1);
            name[close - p - 1] = '\0';
            FileNameBuffer upper;
            found = getenv(hostEnvironmentName(name, upper));
        }
        if (found != NULL)
        {
            text = found;
            length = strlen(found);
            p = close + 1;
        }
        else
        {
            // a % that starts no reference to a variable is itself, and the
            // next % may start one
            p++;
        }
        if (used + length + 1 > size)
        {
            size = (used + length + 1) * 2;
            char *larger = (char *)realloc(result, size);
            if (larger == NULL)
            {
                free(result);
                return NULL;
            }
            result = larger;
        }
        memcpy(result + used, text, length);
        used += length;
    }
    result[used] = '\0';
    return result;
}


/**
 * SET name=value in this process, as native ooRexx does on Windows: the value
 * with its %name% expanded; the name as it is (blanks too), the host's case.
 */
static bool processSet(RexxExitContext *context, const char *command, const char *cmd, RexxObjectPtr &rc)
{
    const char *equal = strchr(cmd, '=');
    if (equal == NULL)
    {
        return false;                   // cmd.exe lists the variables
    }
    const char *st = cmd + 4;
    while (*st == ' ')
    {
        st++;
    }
    if (st == equal)
    {
        return false;                   // cmd.exe gives the error message
    }
    AutoFree name = (char *)malloc(equal - st + 1);
    AutoFree value = expandVariables(equal + 1);
    if (name == NULL || value == NULL)
    {
        return false;
    }
    memcpy(name, st, equal - st);
    name[equal - st] = '\0';
    FileNameBuffer upper;
    if (setenv(hostEnvironmentName(name, upper), value, 1) != 0)
    {
        context->RaiseCondition("ERROR", context->String(command), NULLOBJECT,
          context->WholeNumberToObject(HOST_ERRNO(errno)));
        rc = NULLOBJECT;
    }
    else
    {
        rc = context->False();
    }
    return true;
}


/**
 * A change of drive ("D:"): to that drive's current directory, as
 * _chdrive() does natively.
 */
static void processDrive(RexxExitContext *context, const char *command, char letter, RexxObjectPtr &rc)
{
    int error = 0;
    letter = (char)toupper((unsigned char)letter);
    if (letter < 'A' || letter > 'Z')
    {
        error = 15;                     // The system cannot find the drive specified.
    }
    else
    {
        char drive[3] = { letter, ':', '\0' };
        if (chdir(drive) != 0)
        {
            error = HOST_ERRNO(errno);
        }
    }
    if (error != 0)
    {
        context->RaiseCondition("ERROR", context->String(command), NULLOBJECT,
          context->WholeNumberToObject(error));
        rc = NULLOBJECT;
    }
    else
    {
        rc = context->False();
    }
}


/**
 * CD dir or CHDIR dir in this process, as native ooRexx does on Windows:
 * "CD D:" changes the drive; the quotes are removed.
 */
static bool processCd(RexxExitContext *context, const char *command, const char *cmd, size_t verbLength, RexxObjectPtr &rc)
{
    const char *st = cmd + verbLength;
    while (*st == ' ')
    {
        st++;
    }
    if (*st == '\0')
    {
        return false;                   // cmd.exe shows the directory
    }
    // trailing blanks are not part of the directory name ("cd .. "); then
    // the quotes go
    size_t length = strlen(st);
    while (length > 0 && st[length - 1] == ' ')
    {
        length--;
    }
    if (length == 2 && st[1] == ':')
    {
        processDrive(context, command, st[0], rc);
        return true;
    }
    AutoFree directory = (char *)malloc(length + 1);
    if (directory == NULL)
    {
        return false;
    }
    size_t used = 0;
    for (size_t i = 0; i < length; i++)
    {
        if (st[i] != '"')
        {
            directory[used++] = st[i];
        }
    }
    directory[used] = '\0';
    if (chdir(directory) != 0)
    {
        context->RaiseCondition("ERROR", context->String(command), NULLOBJECT,
          context->WholeNumberToObject(HOST_ERRNO(errno)));
        rc = NULLOBJECT;
    }
    else
    {
        rc = context->False();
    }
    return true;
}


/**
 * The commands native ooRexx runs in its own process on Windows (its
 * SystemCommands.cpp): SET name=value, CD dir, CHDIR dir, and a drive, "D:";
 * caseless, without redirection (< > | & outside quotes), after a leading
 * @ and blanks.
 */
bool WindowsShell::inProcess(RexxExitContext *context, const char *command, RexxObjectPtr &rc)
{
    const char *cmd = command[0] == '@' ? command + 1 : command;
    bool inQuotes = false;
    for (const char *p = cmd; *p != '\0'; p++)
    {
        if (*p == '"')
        {
            inQuotes = !inQuotes;
        }
        else if (!inQuotes && strchr("<>|&", *p) != NULL)
        {
            return false;
        }
    }
    while (*cmd == ' ')
    {
        cmd++;
    }
    if (strncasecmp(cmd, "set ", 4) == 0)
    {
        return processSet(context, command, cmd, rc);
    }
    if (strncasecmp(cmd, "cd ", 3) == 0)
    {
        return processCd(context, command, cmd, 3, rc);
    }
    if (strncasecmp(cmd, "chdir ", 6) == 0)
    {
        return processCd(context, command, cmd, 6, rc);
    }
    if (cmd[0] != '\0' && cmd[1] == ':' && (cmd[2] == ' ' || cmd[2] == '\0'))
    {
        processDrive(context, command, cmd[0], rc);
        return true;
    }
    return false;
}


HostShell *windowsHostShell()
{
    static WindowsShell windowsShell;
    return &windowsShell;
}
