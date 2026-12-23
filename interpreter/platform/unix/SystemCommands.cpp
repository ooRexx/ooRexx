/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 1995, 2004 IBM Corporation. All rights reserved.             */
/* Copyright (c) 2005-2026 Rexx Language Association. All rights reserved.    */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/* Redistribution and use in source and binary forms, with or                 */
/* without modification, are permitted provided that the following            */
/* conditions are met:                                                        */
/*                                                                            */
/* Redistributions of source code must retain the above copyright             */
/* notice, this list of conditions and the following disclaimer.              */
/* Redistributions in binary form must reproduce the above copyright          */
/* notice, this list of conditions and the following disclaimer in            */
/* the documentation and/or other materials provided with the distribution.   */
/*                                                                            */
/* Neither the name of Rexx Language Association nor the names                */
/* of its contributors may be used to endorse or promote products             */
/* derived from this software without specific prior written permission.      */
/*                                                                            */
/* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS        */
/* "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT          */
/* LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS          */
/* FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT   */
/* OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,      */
/* SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED   */
/* TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,        */
/* OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY     */
/* OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING    */
/* NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS         */
/* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.               */
/*                                                                            */
/*----------------------------------------------------------------------------*/
/******************************************************************************/
/* REXX UNIX  Support                                                         */
/*                                                                            */
/* unix specific command processing routines                                  */
/*                                                                            */
/******************************************************************************/

#include <string.h>
#include <ctype.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdio.h>
#include <spawn.h>
#include <fcntl.h>

#include "RexxCore.h"
#include "StringClass.hpp"
#include "Activity.hpp"
#include "ActivityManager.hpp"
#include "SystemInterpreter.hpp"
#include "InterpreterInstance.hpp"
#include "SysInterpreterInstance.hpp"
#include "SysThread.hpp"
#include "SysFile.hpp"                // HOST_ERRNO
#if defined(ORX_WASM)
#include "SysWasmHost.hpp"
#include "SystemCommandsHosted.hpp"   // commands as processes of the host (platform/hosted)
#include "SysFileSystemHosted.hpp"     // a host whose file names are its own (platform/hosted)
#endif

#include "RexxInternalApis.h"
#include <sys/types.h>
#include <pwd.h>
#include <limits.h>
#include <errno.h>

// "sh" should be our initial ADDRESS() environment across all Unix platforms
#define SYSINITIALADDRESS "sh"

#define MAX_COMMAND_ARGS 400
#define UNKNOWN_COMMAND 127                 /* unknown command return code    */

#define EXPORT_FLAG 1
#define SET_FLAG    2
#define UNSET_FLAG  3
#define MAX_VALUE   1280

// a thread that writes INPUT data to the command pipe
class InputWriterThread : public SysThread
{

public:
    inline InputWriterThread() : SysThread(),
        pipe(0), inputBuffer(NULL), bufferLength(0), error(0) { }
    // A thread that was started is waited for: when ioCommandHandler() returns
    // early, it may still be using its pipe and buffer.
    inline ~InputWriterThread() { waitForTermination(); }

    void start(int _pipe)
    {
        pipe = _pipe;
        SysThread::createThread();
    }

    virtual void dispatch()
    {

        if (inputBuffer != NULL && bufferLength > 0)
        {
            if (write(pipe, inputBuffer, bufferLength) < 0)
            {
                // We may receive EPIPE, which we only expect if a spawned
                // command finishes while we're still busy trying to pipe
                // our input.  The command may simply not need (i. e. want
                // to read) our input.  We dont' consider this an error.
                if (errno != EPIPE)
                {
                    error = errno;
                }
            }
        }
        close(pipe);
    }

    int         pipe;             // the pipe we read the data from
    const char *inputBuffer;      // the buffer of data to write
    size_t      bufferLength;     // the length of the read data
    int         error;            // and error that resulted.
};


// a thread that reads ERROR data from the command pipe
class ErrorReaderThread : public SysThread
{

public:
    inline ErrorReaderThread() : SysThread(),
        pipe(0), errorBuffer(NULL), bufferLength(0), error(0) { }
    // A thread that was started is waited for before its buffer is freed:
    // when ioCommandHandler() returns early, it may still be reading into it
    // (and reallocating it).
    inline ~ErrorReaderThread()
    {
        waitForTermination();
        if (errorBuffer != NULL)
        {
            free(errorBuffer);
        }
    }

    void start(int _pipe)
    {
        pipe = _pipe;
        SysThread::createThread();
    }

    virtual void dispatch()
    {
        bufferLength = 0;
        size_t bufferAllocation = PIPE_BUF;

        // allocate the initial buffer
        if ((errorBuffer = (char *)malloc(PIPE_BUF)) == NULL)
        {
            error = errno;
            return;
        }
        ssize_t length;

        // Read until we hit EOF or an error.  Whenever the buffer gets too
        // small, we reallocate it with twice the size.
        while ((length = read(pipe, &errorBuffer[bufferLength], bufferAllocation - bufferLength)) > 0)
        {
            bufferLength += length;
            // do we need to increase our buffer allocation?
            if (bufferLength >= bufferAllocation)
            {
                bufferAllocation += PIPE_BUF;  // add another increment
                char *largerBuffer = (char *)realloc(errorBuffer, bufferAllocation);
                if (largerBuffer == NULL)
                {
                    error = errno;
                    return;
                }
                errorBuffer = largerBuffer;
            }
        }
        if (length < 0) // error reading pipe
        {
            error = errno;
            return;
        }
        close(pipe);
    }

    int    pipe;                  // the pipe we read the data from
    char  *errorBuffer;           // dynamically allocated once we start reading
    size_t bufferLength;          // the length of the read data
    int    error;                 // and error that resulted.
};


/**
 * Retrieve the globally default initial address.
 *
 * @return The string name of the default address.
 */
RexxString *SystemInterpreter::getDefaultAddressName()
{
#if defined(ORX_WASM)
    // a host whose shell is not a Unix shell: its environment
    if (hostShell() != NULL)
    {
        return new_string(hostShell()->name());
    }
#endif
    return GlobalNames::INITIALADDRESS;
}

/**
 * Expand the value of an "export" (or "set") command as a shell would, for
 * the simple cases: double quotes are removed and $NAME or ${NAME} inside
 * them is expanded; single quotes are removed and nothing inside them is
 * expanded; a backslash outside single quotes keeps the next character as
 * it is. An undefined variable expands to nothing, and a "$" that is not
 * followed by a name is kept.
 *
 * @param value  The part of the command after the "=".
 *
 * @return A malloc'ed string with the expanded value, or NULL if out of memory.
 */
char *expandExportValue(const char *value)
{
    size_t size = strlen(value) + 1;
    size_t length = 0;
    char *result = (char *)malloc(size);
    if (result == NULL)
    {
        return NULL;
    }

    bool inDouble = false;
    bool inSingle = false;
    const char *p = value;
    while (*p != '\0')
    {
        const char *piece = p;           // what we append in this round
        size_t pieceLength = 1;
        char nameBuffer[256];

        if (inSingle)
        {
            if (*p == '\'')
            {
                inSingle = false;
                pieceLength = 0;
            }
        }
        else if (*p == '\\' && *(p + 1) != '\0')
        {
            p++;
            piece = p;
        }
        else if (*p == '"')
        {
            inDouble = !inDouble;
            pieceLength = 0;
        }
        else if (*p == '\'' && !inDouble)
        {
            inSingle = true;
            pieceLength = 0;
        }
        else if (*p == '$')
        {
            const char *start = p + 1;
            bool braced = *start == '{';
            if (braced)
            {
                start++;
            }
            const char *end = start;
            while (*end == '_' || isalnum((unsigned char)*end))
            {
                end++;
            }
            size_t nameLength = end - start;
            if (nameLength > 0 && nameLength < sizeof(nameBuffer) && (!braced || *end == '}'))
            {
                memcpy(nameBuffer, start, nameLength);
                nameBuffer[nameLength] = '\0';
                piece = getenv(nameBuffer);
                pieceLength = piece == NULL ? 0 : strlen(piece);
                p = braced ? end : end - 1;   // the last character we consumed
            }
        }

        if (pieceLength > 0)
        {
            if (length + pieceLength + 1 > size)
            {
                size = (length + pieceLength + 1) * 2;
                char *larger = (char *)realloc(result, size);
                if (larger == NULL)
                {
                    free(result);
                    return NULL;
                }
                result = larger;
            }
            memcpy(result + length, piece, pieceLength);
            length += pieceLength;
        }
        p++;
    }
    result[length] = '\0';
    return result;
}


/**
 * Is this the character that escapes the next one in a command's arguments?
 */
static inline bool isEscape(char c)
{
#if defined(ORX_WASM)
    // a host whose shell is not a Unix shell says (platform/hosted)
    if (hostShell() != NULL)
    {
        return hostShell()->isEscape(c);
    }
#endif
    return c == '\\';
}


/**
 * Handle an "export", "set" or "unset" command in the same process.
 *
 * "export NAME=value" and "set NAME=value" set the variable, with the value
 * expanded as a shell would (see expandExportValue()); "unset NAME" removes
 * it. The environment is changed only through setenv() and unsetenv(), which
 * own the strings they keep: an entry is never freed here, since it may
 * belong to setenv() (VALUE(..., 'ENVIRONMENT'), ENDLOCAL), which keeps it
 * and may hand it out again.
 *
 * @param context The exit context.
 * @param cmd     The command, from its keyword on.
 * @param rc      Where the return code goes.
 * @param flag    EXPORT_FLAG, SET_FLAG or UNSET_FLAG.
 *
 * @return true if the command was handled here, false if it is left to the shell.
 */
bool sys_process_export(RexxExitContext *context, const char * cmd, RexxObjectPtr &rc, int flag)
{
    const char *st;
    if (flag == EXPORT_FLAG)
    {
        st = &cmd[6];
    }
    else if (flag == UNSET_FLAG)
    {
        st = &cmd[5];
    }
    else
    {
        st = &cmd[3];
    }
    while ((*st) && (*st == ' '))
    {
        st++;
    }

    // "export" or "set" with only blanks: the shell lists the variables
    if (((flag == EXPORT_FLAG) || (flag == SET_FLAG)) && (*st == '\0'))
    {
        return false;
    }

    const char *equal = strchr(st, '=');

    // no assignment operator: the operating system treats this like no
    // command, and so do we (unless it redirects its output)
    if ((equal == NULL) && (flag != UNSET_FLAG))
    {
        if ((strchr(st, '|')) || (strchr(st, '>')))
        {
            return false;
        }
        rc = context->False();
        return true;
    }

    // an '=' for unset: leave it to the shell, which gives the error message
    if ((equal != NULL) && (flag == UNSET_FLAG))
    {
        return false;
    }

    int result = 0;
    if (flag == UNSET_FLAG)
    {
        // a name that unsetenv() refuses (empty) is not set, so nothing to do
        if (*st != '\0')
        {
            result = unsetenv(st);
        }
    }
    else
    {
        // no name before the '=': leave it to the shell, which gives the error message
        size_t nameLength = (size_t)(equal - st);
        if (nameLength == 0)
        {
            return false;
        }
        char *name = (char *)malloc(nameLength + 1);
        if (name == NULL)
        {
            return false;
        }
        memcpy(name, st, nameLength);
        name[nameLength] = '\0';

        // the value expanded as a shell would do it
        char *expanded = expandExportValue(equal + 1);
        if (expanded == NULL)
        {
            free(name);
            return false;
        }
        result = setenv(name, expanded, 1);
        free(expanded);
        free(name);
    }

    if (result != 0)
    {
        // an ERROR condition, as the shell would give a non-zero return code
        context->RaiseCondition("ERROR", context->String(cmd), NULL, context->WholeNumberToObject(HOST_ERRNO(errno)));
        return true;
    }
    rc = context->False();
    return true;
}


/* Returns a copy of s without quotes. Escaped characters are kept unchanged */
char *unquote(const char *s)
{
    if ( s == NULL )
    {
        return NULL;
    }
    size_t size = strlen(s) + 1;
    char *unquoted = (char*)malloc(sizeof(char)*size);
    if ( unquoted == NULL )
    {
        return NULL;
    }
    char *u = unquoted;
    char c;
    bool escape = false;
    do
    {
        c = *s;
        if ( escape )
        {
            *u++ = *s;
            escape = false;
        }
        else if ( isEscape(c) )
        {
            escape = true;
        }
        else if ( c != '"' )
        {
            *u++ = *s;
        }
        s++;
    }
    while ( c != '\0' );
    return unquoted;
}


/* Handle "cd XXX" command in same process */
bool sys_process_cd(RexxExitContext *context, const char * cmd, RexxObjectPtr rc)
{
    const char * st;
    const char *home_dir = NULL;            /* home directory path        */
    char *dir_buf = NULL;             /* full directory path        */
    size_t bufSize;
    const char *slash;                      /* ptr to '/'                 */
    struct passwd *ppwd;

    st = &cmd[2];
    while ((*st) && (*st == ' '))
    {
        st++;
    }
    if ((!*st) || (strlen(cmd) == 2))
    {
#if defined(ORX_WASM)
        // a host whose shell is not a Unix shell may give a bare CD a meaning
        if (hostShell() != NULL && hostShell()->runsBareCd())
        {
            return false;
        }
#endif
        home_dir = getenv("HOME");
        if (!home_dir)
        {
            return false;
        }
        dir_buf = (char *)malloc(strlen(home_dir)+1);
        strcpy(dir_buf, home_dir);
    }                                  /* if no user name            */
#if defined(ORX_WASM)
    // a host's names have no ~ (cd ~ is a directory named ~)
    else if (hostFileNames() != NULL)
    {
        dir_buf = strdup(st);
    }
#endif
    else if (*(st) == '~' && (*(st+1) == '\0' || *(st+1) == '/'|| *(st+1) == ' ' ))
    {
        if (*(st+1) == '/')              /* if there is a path         */
        {
            st +=2;                        /* jump over '~/'             */
                                           /* get home directory path    */
            home_dir = getenv("HOME");     /* from the environment       */
            if (!home_dir)                  /* if no home dir info        */
            {
                return false;
            }
            /* get space for the buf      */
            bufSize = strlen(home_dir) + strlen(st) + 2;
            dir_buf = (char *)malloc(bufSize);
            if (!dir_buf)
            {
                return false;
            }
            /* merge the strings          */
            snprintf(dir_buf, bufSize, "%s/%s", home_dir, st);
        }
        else
        {
            /* get home directory path    */
            home_dir = getenv("HOME");     /* from the environment       */
            if (!home_dir)                  /* if no home dir info        */
            {
                return false;
            }
                                           /* get space for the buf      */
            bufSize = strlen(home_dir) + 2;
            dir_buf = (char *)malloc(bufSize);
            if (!dir_buf)
            {
                return false;
            }
            snprintf(dir_buf, bufSize, "%s/", home_dir);
        }
    }
    else if (*(st) == '~')             /* cmd is '~username...'      */
    {
        st++;                            /* jump over '~'              */
        slash = strchr(st,'/');          /* search for '/'             */
        if (!slash)                      /* if no '/'                  */
        {
            /* rest of string is username */
            ppwd = getpwnam(st);           /* get info about the user    */
            if (ppwd == NULL || ppwd->pw_dir == NULL)
            {
                return false;
            }
                                           /* get space for the buf      */
            bufSize = strlen(ppwd->pw_dir) + 2;
            dir_buf = (char *)malloc(bufSize);
            if (!dir_buf)
            {
                return false;
            }
            /* merge the strings          */
            snprintf(dir_buf, bufSize, "%s/", ppwd->pw_dir);
        }
        else                            /* there is a slash           */
        {
            char username[256];            // need to copy the user name
            memcpy(username, st, slash - st);
            username[slash - st] = '\0';

            ppwd = getpwnam(username);     /* get info about the user    */
            if (ppwd == NULL || ppwd->pw_dir == NULL)
            {
                return false;
            }
            slash++;                       /* step over the slash        */
                                           /* get space for the buf      */
            bufSize = strlen(ppwd->pw_dir) + strlen(slash) + 2;
            dir_buf = (char *)malloc(bufSize);
            if (!dir_buf)
            {
                return false;
            }
            /* merge the strings          */
            snprintf(dir_buf, bufSize, "%s/%s", ppwd->pw_dir, slash);
        }
    }
    else
    {
        dir_buf = strdup(st);
    }

    // trailing blanks are not part of the directory name ('cd "dir" '),
    // unless escaped
    size_t length = strlen(dir_buf);
    while (length > 0 && dir_buf[length - 1] == ' ' && (length < 2 || dir_buf[length - 2] != '\\'))
    {
        dir_buf[--length] = '\0';
    }

    char *unquoted = unquote(dir_buf);
    if (unquoted == NULL)
    {
        free(dir_buf);
        return false;
    }
    int errCode = chdir(unquoted);
    if (errCode < 0)
    {
        errCode = HOST_ERRNO(errno);
    }
    free(unquoted);

    free(dir_buf);
    if (errCode != 0)
    {
        // non-zero is an error condition
        context->RaiseCondition("ERROR", context->String(cmd), NULL, context->WholeNumberToObject(errCode));
    }
    else
    {
        rc = context->False();
    }
    return true;
}


/**
 * Breaks up a command string into whitespace-delimited pieces. Whitespace-
 * delimited double-quoted strings are treated as a single argument.
 *
 * @param parm_cmd   The command string.
 * @param argPtr     The "argv" array.
 *
 * @return           True if command parsed successfully, else false.
 */
bool scan_cmd(const char *parm_cmd, char **argPtr)
{
    char *cmd = strdup(parm_cmd);        /* Allocate for copy          */

    char *end = cmd + strlen(cmd);       /* Find the end of the command*/

    /* This loop scans our copy of the command, setting pointers in    */
    /* the args[] array to point to each of the arguments, and null-   */
    /* terminating each one of them.                                   */

    /* LOOP INVARIANT:                                                 */
    /* pos points to the next character of the command to be examined. */
    /* i indicates the next element of the args[] array to be loaded.  */
    size_t i = 0;                               /* Start with args[0]         */
    logical_t quoted = false;
    for (char *pos = cmd; pos < end; pos++)
    {
        while (*pos==' ' || *pos=='\t')
        {
            pos++;                           /* Skip to first non-white    */
        }

        if (*pos == '\0')                  /* If we're at the end,       */
        {
            break;                           /* get out.                   */
        }

        /* If at this point, we've used up all but one of the available  */
        /* elements of our args[] array, let the user know, and we must  */
        /* terminate.                                                    */
        if (i == MAX_COMMAND_ARGS)
        {
            return false;
        }

        if (*pos == '"')               // start of a quoted part?
        {
            quoted = true;             // we're now within quotes
            *pos++ = '\0';             // remove and skip the quote character
        }

        argPtr[i++] = pos;                 /* Point to current argument  */
                                           /* and advance i to next      */
                                           /* element of args[]          */
        if (quoted)
        {   // look for next quote followed by whitespace or end of command
            while (!(*pos == '\0' ||
                    (*(pos - 1) == '"' && (*pos == ' ' || *pos == '\t' ))))
            {
                pos++;
            }
            if (*(pos - 1) == '"')
            {
                quoted = false;        // we're again outside of any quotes
                *(pos - 1) = '\0';     // remove the quote character
            }
        }
        else
        {   // look for next whitespace or end of command
            while (*pos != ' ' && *pos != '\t' && *pos != '\0')
            {
                pos++;
            }
        }
        *pos = '\0';                       /* Null-terminate this arg    */

    }

    /* Finally, put a null pointer in args[] to indicate the end.      */
    argPtr[i] = NULL;
    return true;
}

/**
 * Try to handle special commands like "cd" or "export" internally.  This will
 * work if we have a simple commend with no redirection, piping, or such.
 *
 * @param context    The Exit oontext.
 * @param cmd        The command string.
 * @param rc         The operating system return code.
 *
 * @return           True if command was handled, false otherwise.
 */
logical_t handleCommandInternally(RexxExitContext *context, char *cmd, RexxObjectPtr rc)
{
    /* check for redirection symbols, ignore them when enclosed in double quotes.
       escaped quotes are ignored. */
    bool noDirectInvoc = false;
    bool inQuotes = false;
    bool escape = false;
    size_t i;
    for (i = 0; i<strlen(cmd); i++)
    {
        if (escape)
        {
            escape = false;
        }
        else if (cmd[i] == '\\')
        {
            escape = true;
        }
        else if (cmd[i] == '"')
        {
            inQuotes = !inQuotes;
        }
        else
        {
            /* if we're in the unquoted part and the current character is one of */
            /* the redirection characters or the & for multiple commands then we */
            /* will no longer try to invoke the command directly                 */
            if (!inQuotes && (strchr("<>|&;", cmd[i]) != NULL))
            {
                noDirectInvoc = true;
                break;
            }
        }
    }

    if (!noDirectInvoc)
    {
        // execute special commands in the same process; leading blanks are
        // skipped (" cd dir"), but we don't handle formats like "'cd'"
        while (*cmd == ' ' || *cmd == '\t')
        {
            cmd++;
        }
        if (strcmp("cd", cmd) == 0 || strncmp("cd ", cmd, 3) == 0)
        {
            return sys_process_cd(context, cmd, rc);
        }
        if (strncmp("set ", cmd, 4) == 0)
        {
            return sys_process_export(context, cmd, rc, SET_FLAG);
        }
        if (strncmp("unset ", cmd, 6) == 0)
        {
            return sys_process_export(context, cmd, rc, UNSET_FLAG);
        }
        if (strncmp("export ", cmd, 7) == 0)
        {
            return sys_process_export(context, cmd, rc, EXPORT_FLAG);
        }
    }
    return false;
}


/**
 * Raises syntax error 98.923 Address command redirection failed.
 *
 * @param context    The Exit context.
 * @param errCode    The operating system error code.
 */
RexxObjectPtr ErrorRedirection(RexxExitContext *context, int errCode)
{
    // raise 98.923 Address command redirection failed
    context->RaiseException1(Error_Execution_address_redirection_failed,
      context->CString(strerror(errCode)));
    return NULLOBJECT;
}

/**
 * Raises a FAILURE condition.
 *
 * @param context    The Exit context.
 * @param command    The command name and arguments.
 */
RexxObjectPtr ErrorFailure(RexxExitContext *context, CSTRING commandString)
{
    context->RaiseCondition("FAILURE", context->String(commandString),
      NULLOBJECT, context->WholeNumberToObject(UNKNOWN_COMMAND));
    return NULLOBJECT;
}


#if !defined(ORX_WASM)
/**
 * Create a pipe that is not inherited by the commands we run.
 *
 * @param ends   The two file descriptors: [0] is the read end, [1] is the
 *               write end.
 *
 * @return 0 if the pipe was created, -1 (and errno set) if not.
 */
static int createCommandPipe(int ends[2])
{
#if defined(HAVE_PIPE2)
    return pipe2(ends, O_CLOEXEC);
#else
    // Without pipe2() (macOS), a command that another thread starts between
    // these calls still inherits the pipe.
    if (pipe(ends) != 0)
    {
        return -1;
    }
    if (fcntl(ends[0], F_SETFD, FD_CLOEXEC) == -1 || fcntl(ends[1], F_SETFD, FD_CLOEXEC) == -1)
    {
        int fcntlError = errno;
        close(ends[0]);
        close(ends[1]);
        errno = fcntlError;
        return -1;
    }
    return 0;
#endif
}
#endif


/**
 * A redirecting test command handler.
 *
 * @param context    The Exit context.
 * @param address    The environment name.
 * @param command    The command name and arguments.
 * @param ioContext  The IO Redirector context.
 */
RexxObjectPtr RexxEntry ioCommandHandler(RexxExitContext *context, RexxStringObject address, RexxStringObject command, RexxIORedirectorContext *ioContext)
{
    pid_t pid;
    int status;
    char* argv[MAX_COMMAND_ARGS + 1];
    // If SYSSHELLPATH could ever grow longer than 128 chars
    // then this array size will need to be increased.
    char shell[128 + 1 + 256 + 1]; // SYSSHELLPATH plus "/" plus environment name

    CSTRING environment = context->CString(address);
    CSTRING commandString = context->CString(command);
#if defined(ORX_WASM)
    AutoFree hostLine;                 // what a host's shell is given
    bool verbatim = false;             // and whether as it is
#endif

    if (Utilities::strCaselessCompare("path", environment) == 0)
    {   // For the no-shell "direct" environment we need to break the command
        // string into a command name and separate arguments each (we have no
        // shell to do this for us).
        if (!scan_cmd(commandString, argv))
        {   // too many arguments
            return ErrorFailure(context, commandString);
        }
        // posix_spawnp() will fault if argv[0] is NULL.  Fix this.
        if (argv[0] == NULL)
        {
            argv[0] = (char*)"";
            argv[1] = NULL;
        }
    }
#if defined(ORX_WASM)
    // a host whose shell is not a Unix shell says how the command is run
    else if (hostShell() != NULL)
    {
        if (!hostShell()->command(environment, commandString, argv, shell, sizeof(shell), hostLine, verbatim))
        {
            return ErrorFailure(context, commandString);
        }
    }
#endif
    else
    {   // Set up the full path to the requested shell.
        strcpy(shell, SYSSHELLPATH);
        if (shell[strlen(shell) - 1] != '/')
        {   // append slash if we don't have one yet
            strcat(shell, "/");
        }
        if (strlen(environment) == 0 ||
         Utilities::strCaselessCompare("command", environment) == 0 ||
         Utilities::strCaselessCompare("system", environment) == 0)
        {   // for environments "", "command" and "system" we use "sh" as shell
            strcat(shell, "sh");
        }
        else
        {   // for all other environment names we use this name in lower case
            strcat(shell, environment);
            Utilities::strlower(shell);
        }

        argv[0] = (char*)shell;
        argv[1] = (char*)"-c";
        argv[2] = (char*)commandString;
        argv[3] = NULL;
    }

#if defined(ORX_WASM)
    return hostCommandHandler(context, commandString, argv, ioContext, verbatim);
#else
    if (ioContext->IsRedirectionRequested())
    {
        InputWriterThread inputThread; // separate thread if we need to write INPUT
        ErrorReaderThread errorThread; // separate thread if we need to read ERROR
        bool need_to_write_input = false;
        bool need_to_read_output = false;
        bool need_to_read_error = false;
        int input[2], output[2], error[2];

        posix_spawn_file_actions_t action;
        posix_spawn_file_actions_init(&action);

        // Create stdin, stdout, and stderr pipes as requested.
        // createCommandPipe() returns two file descriptors: [0] is the pipe
        // read end, [1] is the pipe write end.  Of each pipe *we* will only
        // ever use one end, and the child process (i. e. the command to be
        // run) the other end.  Therefore we and the child will close any
        // unused ends.  The pipes are close-on-exec: a command that another
        // thread runs meanwhile must not inherit them, as it would keep them
        // open, and our child would not see the end of its input until that
        // command ends.  The dup2() copies the child uses as its stdin, stdout
        // and stderr are not close-on-exec.  In addition,
        // we also prepare any file actions that are to be be done by the child.
        // These actions are collected with posix_spawn_file_actions()

        // is stdin redirection requested?
        if (ioContext->IsInputRedirected())
        {
            if (createCommandPipe(input) != 0) // create stdin pipe
            {
                return ErrorRedirection(context, errno);
            }
            posix_spawn_file_actions_adddup2(&action, input[0], 0); // stdin reads from pipe
            posix_spawn_file_actions_addclose(&action, input[1]); // close unused write end in child
            need_to_write_input = true;
        }

        // is stdout redirection requested?
        if (ioContext->IsOutputRedirected())
        {
            if (createCommandPipe(output) != 0) // create stdout pipe
            {
                return ErrorRedirection(context, errno);
            }
            // do we want interleaved stdout and stderr redirection?
            // this is a special case .. we just redirect stderr to stdout upfront
            if (ioContext->AreOutputAndErrorSameTarget())
            {
                posix_spawn_file_actions_adddup2(&action, output[1], 2); //stderr writes to pipe
            }
            posix_spawn_file_actions_adddup2(&action, output[1], 1); //stdout writes to pipe
            posix_spawn_file_actions_addclose(&action, output[0]); // close unused read end in child
            need_to_read_output = true;
        }

        // now stderr redirection
        // if both stdout and stderr are to be redirected to the same object, then
        // everything was already set up in the previous stdout redirection step
        if (ioContext->IsErrorRedirected() && !ioContext->AreOutputAndErrorSameTarget())
        {
            if (createCommandPipe(error) != 0) // create stderr pipe
            {
                return ErrorRedirection(context, errno);
            }
            posix_spawn_file_actions_adddup2(&action, error[1], 2); // stderr writes to pipe
            posix_spawn_file_actions_addclose(&action, error[0]); // close unused read end in child
            need_to_read_error = true;
        }

        // ok, everything is set up accordingly, let's fork the redirected command
        if (posix_spawnp(&pid, argv[0], &action, NULL, argv, getEnvironment()) != 0)
            {
                return ErrorFailure(context, commandString);
            }

        // Close all unneeded read- and write ends
        if (need_to_write_input)
        {
            close(input[0]); // we close our unused stdout pipe write end
        }
        if (need_to_read_output)
        {
            close(output[1]); // we close our unused stdout pipe write end
        }
        if (need_to_read_error)
        {
            close(error[1]); // we close our unused stderr pipe write end
        }

        if (need_to_write_input)
        {
            ioContext->ReadInputBuffer(&inputThread.inputBuffer, &inputThread.bufferLength);
            // we start a separate thread to write INPUT data to the input pipe
            inputThread.start(input[1]);
        }
        if (need_to_read_error)
        {
            // we start a separate thread to read ERROR data from the error pipe
            errorThread.start(error[0]);
        }

        // do we need to read OUTPUT from the stdout pipe?
        // we run this in the main thread instead of starting another new thread
        // if we have stdout and sterr interleaved, we'll read both of them here
        if (need_to_read_output)
        {
            // According to POSIX.1 PIPE_BUF is at least 512 bytes; on Linux
            // it's 4096 bytes.
            char outputBuffer[PIPE_BUF];
            ssize_t outputLength;

            while ((outputLength = read(output[0], &outputBuffer, PIPE_BUF)) > 0)
            {
                ioContext->WriteOutputBuffer(outputBuffer, outputLength);
            }
            if (outputLength != 0) // 0 is EOF, success
            {
                int readError = errno;
                // close our end, so that a command still writing to its
                // stdout does not block, and the ERROR and INPUT threads
                // (which the destructors wait for) can finish
                close(output[0]);
                return ErrorRedirection(context, readError);
            }
            close(output[0]);
        }

        // did we start an ERROR thrad?
        if (need_to_read_error)
        {
            // wait for the ERROR thread to finish
            errorThread.waitForTermination();
            if (errorThread.bufferLength > 0)
            {   // return what the ERROR thread read from its pipe
                ioContext->WriteErrorBuffer(errorThread.errorBuffer, errorThread.bufferLength);
            }
            // the ERROR thread may have encountered an error .. raise it now
            if (errorThread.error != 0)
            {
                return ErrorRedirection(context, errorThread.error);
            }
        }

        // if we started an INPUT thread, wait until it finishes
        if (need_to_write_input)
        {
            inputThread.waitForTermination();
            // the INPUT thread may have encountered an error .. raise it now
            if (inputThread.error != 0)
            {
                return ErrorRedirection(context, inputThread.error);
            }
        }

        posix_spawn_file_actions_destroy(&action);
    }
    else // no redirection requested
    {
        // try to handle special commands like 'cd' or 'export' internally
        RexxObjectPtr rc = NULLOBJECT;

        if (handleCommandInternally(context, (char*)commandString, rc))
        {   // the command was handled in this thread
            return rc;
        }
        else
        {   // to run the command we spawn another thread
            if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, getEnvironment()) != 0)
            {
                return ErrorFailure(context, commandString);
            }
        }
    }

    // wait for our child, the forked command
    pid_t ended = waitpid(pid, &status, 0);
    int rc;
    if (ended < 0)
    {   // SysWait() on another thread has collected our child, and its status
        // with it, or a signal has interrupted the wait (don't wait again: a
        // HALT must not be delayed until the command ends).  We cannot know
        // how the command ended.
        rc = -1;
    }
    else if (WIFEXITED(status)) // child process ended normal
    {
        rc = WEXITSTATUS(status); // set return code
    }
    else
    {   // child process died
        rc = -(WTERMSIG(status));
        if (rc == 1) // process was stopped
        {
            rc = -1;
        }
    }

    // unknown command code?
    // a FAILURE will be raised for any command returning 127
    if (rc == UNKNOWN_COMMAND)
    {
        return ErrorFailure(context, commandString);
    }
    else if (rc != 0)
    {
        // for any non-zero return code we raise an ERROR condition
        context->RaiseCondition("ERROR", context->String(commandString),
          NULL, context->WholeNumberToObject(rc));
        return NULLOBJECT;
    }
    return context->False(); // zero return code
#endif
}


/**
 * Register the standard system command handlers.
 *
 * @param instance The created instance.
 */
void SysInterpreterInstance::registerCommandHandlers(InterpreterInstance *_instance)
{
    // The default command handler on Unix is "SH"
    // It comes with three aliases named "", "COMMAND", and "SYSTEM"
    // "SYSTEM" is compatible with Regina
    _instance->addCommandHandler("SH",      (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("",        (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("COMMAND", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("SYSTEM",  (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
#if defined(ORX_WASM)
    // a host whose shell is not a Unix shell: its environment
    if (hostShell() != NULL)
    {
        _instance->addCommandHandler(hostShell()->name(), (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    }
#endif

    // The command handlers for shells other than "sh" will only work
    // if a shell with this named is installed on the system
    _instance->addCommandHandler("KSH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("CSH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("BSH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("BASH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("TCSH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
    _instance->addCommandHandler("ZSH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);

    // This is a no-shell environment that searches PATH.  It is named "PATH"
    // which happens to be compatible with Regina.
    _instance->addCommandHandler("PATH", (REXXPFN)ioCommandHandler, HandlerType::REDIRECTING);
}

