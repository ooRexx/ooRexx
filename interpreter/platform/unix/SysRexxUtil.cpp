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
/* REXX unix support                                                          */
/*                                                                            */
/* unix-based system utility functions                                        */
/*                                                                            */
/******************************************************************************/
/**********************************************************************
*                                                                     *
*   This program extends the REXX language by providing many          *
*   REXX external functions.                                          *
*   These are a partial list of functions included:                   *
*       SysCls              -- Clear the screen in a command prompt   *
*                              session                                *
*       SysCurPos           -- Set and/or Query the cursor position   *
*                              in an OS/2 fullscreen or windowed      *
*                              command prompt session.                *
*       SysCurState         -- Make the cursor visible or invisible   *
*                              in an OS/2 fullscreen or windowed      *
*                              command prompt session.                *
*       SysGetKey           -- Returns one by of data indicating the  *
*                              key which was pressed,                 *
*                              in an OS/2 fullscreen or windowed      *
*                              command prompt session.                *
*       SysGetMessage       -- Retrieves a message text from an OS/2  *
*                              message file, substituting values      *
*                              provided.                              *
*       SysMkDir            -- Creates a directory                    *
*       SysVersion          -- Returns the system  Version number     *
*       SysLinVer           -- Returns the Linux Version number       *
*                              command prompt session.                *
*       SysCreateMutexSem   -- Create a Mutex semaphore               *
*       SysOpenMutexSem     -- Open a Mutex semaphore                 *
*       SysCloseMutexSem    -- Close a Mutex semaphore                *
*       SysRequestMutexSem  -- Request a Mutex semaphore              *
*       SysReleaseMutexSem  -- Release a Mutex semaphore              *
*       SysCreateEventSem   -- Create an Event semaphore              *
*       SysOpenEventSem     -- Open an Event semaphore                *
*       SysCloseEventSem    -- Close an Event semaphore               *
*       SysPostEventSem     -- Post an Event semaphore                *
*       SysResetEventSem    -- Reset an Event semaphore               *
*       SysWaitEventSem     -- Wait on an Event semaphore             *
*       SysSetFileDateTime  -- Set the last modified date of a file   *
*       SysGetFileDateTime  -- Get the last modified date of a file   *
*       SysGetErrortext     -- Retrieve textual desc. of error number *
*       SysQueryProcess     -- Get information on current proc/thread *
*                                                                     *
*       SysGetpid           -- CREXX for AIX function support         *
*       SysFork             -- CREXX for AIX function support         *
*       SysWait             -- CREXX for AIX function support         *
*       SysCreatePipe       -- CREXX for AIX function support         *
*                                                                     *
**********************************************************************/
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "oorexxapi.h"

#include <sys/wait.h>                  // wait()
#include <sys/ipc.h>
#include <memory.h>

// not available on macOS and BSDs
#if defined( HAVE_MALLOC_H )
#include <malloc.h>
#endif

#include <fcntl.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <limits.h>
#include <math.h>
#include <limits.h>
#include <sys/stat.h>                  // mkdir()
#include <errno.h>                     // errno variable
#include <stddef.h>
#include <sys/types.h>
#include <sys/utsname.h>               // uname()
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <time.h>
#include <netdb.h>

#if defined( HAVE_SYS_SEM_H )
#include <sys/sem.h>
#endif

#include <dirent.h>                    /* directory functions        */
#include <sys/time.h>                  /* needed for the select func */

#include <time.h>                 /* needed for the select func          */

#if defined( HAVE_SYS_SELECT_H )
#include <sys/select.h>           /* needed for the select func          */
#endif

#if defined( HAVE_SYS_LDR_H )
#include <sys/ldr.h>              /* needed for the load   func          */
#endif

#if defined( HAVE_STRINGS_H )
#include <strings.h>
#endif

#include <utime.h>                /* moved, used by AIX & Linux          */

#if defined( HAVE_SYS_RESOURCE_H )
#include <sys/resource.h>              /* get the getpriority() func */
#endif

#if defined( HAVE_FEATURES_H )
#include <features.h>                 /* catopen()                  */
#endif

#if defined( HAVE_NL_TYPES_H )
#include <nl_types.h>                  /* catopen()                  */
#endif

#include <termios.h>                   /* needed for SysGetKey       */
#include <fnmatch.h>                   /* fnmatch()                  */
#include <libgen.h>                    /* dirname, basename          */

#include "RexxUtilCommon.hpp"
#if defined(ORX_WASM)
#include "SysFileSystemHosted.hpp"     // a host whose file names are its own
#include "SysRexxUtilHosted.hpp"       // a host whose system is its own
#include "SysWasmHost.hpp"             // ORX_WASM_ATTRIBUTE_*
#endif
#include "Utilities.hpp"
#include "RexxInternalApis.h"
#include "SysFile.hpp"                // HOST_ERRNO

#if defined __APPLE__
#define open64 open
// avoid warning: '(l)stat64' is deprecated: first deprecated in macOS 10.6
#define stat64 stat
#define lstat64 lstat
#endif

#define REXXMESSAGEFILE    "rexx.cat"


/*********************************************************************/
/* Numeric Error Return Strings                                      */
/*********************************************************************/

#define  ERROR_NOMEM      "2"          /* Insufficient memory        */

/*********************************************************************/
/****************  REXXUTIL Supporting Functions  ********************/
/****************  REXXUTIL Supporting Functions  ********************/
/****************  REXXUTIL Supporting Functions  ********************/
/*********************************************************************/

/******************************************************************************/
/* getkey: support for SysGetKey                                              */
/******************************************************************************/

// the terminal settings to restore, also from the signal handler
static struct termios originalTerminal;
// set by the signal handler: the process was stopped (Ctrl-Z) and continued
static volatile sig_atomic_t getkeySignaled;

// The signals that end or stop the process while the terminal does not have
// its own settings.
static const int getkeySignals[] = { SIGINT, SIGTERM, SIGQUIT, SIGHUP, SIGTSTP,
                                     SIGSEGV, SIGFPE, SIGILL, SIGBUS, SIGPIPE };
static const size_t getkeySignalCount = sizeof(getkeySignals) / sizeof(getkeySignals[0]);


/**
 * Handler, while getkey() waits, for the signals that nobody else handles:
 * restore the terminal and let the signal do what it does by default.
 *
 * @param sig    The signal number.
 */
static void getkeySignalHandler(int sig)
{
    int savedErrno = errno;
    getkeySignaled = 1;
    tcsetattr(STDIN_FILENO, TCSANOW, &originalTerminal);

    // the default action must be back before raise(), or the signal would
    // come here again, for ever. All signals are blocked in this handler, so
    // the process ends (or stops) when the handler returns.
    struct sigaction defaultAction;
    defaultAction.sa_handler = SIG_DFL;
    sigfillset(&defaultAction.sa_mask);
    defaultAction.sa_flags = 0;
    sigaction(sig, &defaultAction, NULL);
    raise(sig);
    errno = savedErrno;
}


/**
 * Read a key from the terminal, without waiting for Enter.
 *
 * A signal that has a handler (the interpreter's own for SIGINT, SIGTERM and
 * SIGHUP, which raise HALT, or that of a program that embeds the
 * interpreter) is left to that handler, and ends the wait.
 *
 * @param ret    Receives the key as an ASCII-Z string; the null string if
 *               standard input is not a terminal, or if no key was read.
 * @param echo   True if the key should be echoed.
 */
static void getkey(char *ret, bool echo)
{
    ret[0] = '\0';

    // connected to a terminal?
    if (!isatty(STDIN_FILENO))
    {
        return;
    }

#if defined(ORX_WASM)
    // the C library may not be able to set the terminal: the host reads the key
    if (orxWasmReadKey != NULL)
    {
        int key = orxWasmReadKey(echo ? 1 : 0);
        if (key > -2)
        {
            ret[0] = key < 0 ? '\0' : (char)key;
            ret[1] = '\0';
            return;
        }
    }
#endif

    // a host without terminal control (WASI) reads the key as it comes
    bool hasSettings = tcgetattr(STDIN_FILENO, &originalTerminal) == 0;

    struct termios rawTerminal = originalTerminal;
    rawTerminal.c_lflag &= ~ICANON;       // no canonical mode
    if (!echo)
    {
        rawTerminal.c_lflag &= ~ECHO;
    }
    rawTerminal.c_cc[VMIN] = 1;           // read 1 byte before returning
    rawTerminal.c_cc[VTIME] = 0;          // no timeout

    struct sigaction newAction;
    newAction.sa_handler = getkeySignalHandler;
    sigfillset(&newAction.sa_mask);
    newAction.sa_flags = 0;               // no SA_RESTART: see the loop below

    int key;
    do
    {
        getkeySignaled = 0;

        // handle only the signals that would end or stop the process
        bool handled[getkeySignalCount];
        for (size_t i = 0; i < getkeySignalCount; i++)
        {
            struct sigaction oldAction;
            handled[i] = hasSettings && sigaction(getkeySignals[i], NULL, &oldAction) == 0 &&
                         oldAction.sa_handler == SIG_DFL &&
                         sigaction(getkeySignals[i], &newAction, NULL) == 0;
        }

        if (hasSettings)
        {
            tcsetattr(STDIN_FILENO, TCSANOW, &rawTerminal);
        }
        key = getchar();
        if (key == EOF)
        {
            clearerr(stdin);              // an interrupted read is not an error
        }
        if (hasSettings)
        {
            tcsetattr(STDIN_FILENO, TCSANOW, &originalTerminal);
        }

        // and give them back
        struct sigaction defaultAction;
        defaultAction.sa_handler = SIG_DFL;
        sigfillset(&defaultAction.sa_mask);
        defaultAction.sa_flags = 0;
        for (size_t i = 0; i < getkeySignalCount; i++)
        {
            if (handled[i])
            {
                sigaction(getkeySignals[i], &defaultAction, NULL);
            }
        }
        // stopped and continued: go on waiting
    } while (key == EOF && getkeySignaled);

    if (key != EOF)
    {
        ret[0] = (char)key;
        ret[1] = '\0';
    }
}

// below are Windows-specific implementations of TreeFinder methods.
inline char typeOfEntry(mode_t m)
{
    if (S_ISLNK(m))
    {
        return 'l';                // symbolic link
    }
    else if (S_ISBLK(m))
    {
        return 'b';                // block device
    }
    else if (S_ISCHR(m))
    {
        return 'c';                // character device
    }
    else if (S_ISDIR(m))
    {
        return 'd';                // directory
    }
    else if (S_ISFIFO(m))
    {
        return 'p';                // FIFO
    }
    else if (S_ISSOCK(m))
    {
        return 's';                // socket
    }
    else
    {
        return '-';                // regular file
    }
}

/**
 *
 * if this ends in a directory separator, add a *.* wildcard to the end
 */
void TreeFinder::adjustDirectory()
{
    // if just a "*" wildcard, make it a wild card for the current directory
    if (fileSpec == "*")
    {
        fileSpec = "./*";
    }

    // if this ends in a directory separator, add a * wildcard to the end
    else if (fileSpec.endsWith('/'))
    {
        fileSpec += "*";
    }
    // if the end section is either /. or /.., we also add the wildcard
    else if (fileSpec.endsWith("/.") || fileSpec.endsWith("/.."))
    {
        fileSpec += "/*";
    }
    // if the spec starts with a ~, we need to expand the name (not on a
    // host whose file names are its own: ~ is a name like any other there)
#if defined(ORX_WASM)
    if (fileSpec.startsWith('~') && hostFileNames() == NULL)
#else
    if (fileSpec.startsWith('~'))
#endif
    {
        SysFileSystem::canonicalizeName(fileSpec);
    }
}
/**
 * Perform any platform-specific adjustments to the platform specification.
 */
void TreeFinder::adjustFileSpec()
{
    // this is a NOP for unix file systems
}


/**
 * Tests for illegal file name characters in fileSpec. The only really
 * forbidden characters in unix file names are '/' (which is allowed in
 * the path) and '\0' (which is the string terminator. This is really
 * a nop.
 */
void TreeFinder::validateFileSpecName()
{
    // no extra validation required
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        // a new search: a host that remembers attributes forgets them
        hostFileNames()->forgetAttributes();

        // a host whose file names are its own (Windows): its rules, as
        // ooRexx for Windows checks them (platform/windows/SysRexxUtil.cpp):
        // no <, >, | or ", and a colon only second or sixth (C:\, \\?\C:\),
        // once
        if (strpbrk((const char *)fileSpec, "<>|\"") != NULL)
        {
            throw InvalidFileName;
        }
        const char *pos = strchr((const char *)fileSpec, ':');
        if (pos != NULL)
        {
            size_t p = pos - (const char *)fileSpec + 1;
            if ((p != 2 && p != 6) || strchr(pos + 1, ':') != NULL)
            {
                throw InvalidFileName;
            }
        }
    }
#endif
}


/**
 * Perform platform-specific drive checks on the file spec. This only
 * applies to Windows.
 *
 * @return true if this was processed, false if additional work is required.
 */
bool TreeFinder::checkNonPathDrive()
{
    // not a drive, this will need to be prepended by the current directory
    return false;
}

/**
 * Format the system-specific file time, attribute mask, and size for
 * the given file.
 *
 * @param fileName The name of the file.
 */
void formatFileAttributes(TreeFinder *finder, FileNameBuffer &foundFileLine, SysFileIterator::FileAttributes &attributes)
{
    char fileAttr[256];                 // File attribute string of found file

#ifdef AIX
    struct tm stTimestamp;
    struct tm *timestamp = localtime_r(&(attributes.findFileData.st_mtime), &stTimestamp);
#else
    struct tm *timestamp = localtime(&(attributes.findFileData.st_mtime));
#endif

    // tm_year is relative to 1900, with full year coverage of 0001 through 9999
    if (finder->longTime())
    {
        snprintf(fileAttr, sizeof(fileAttr), "%4d-%02d-%02d %02d:%02d:%02d  ",
                 timestamp->tm_year + 1900, timestamp->tm_mon + 1, timestamp->tm_mday,
                 timestamp->tm_hour, timestamp->tm_min, timestamp->tm_sec);
    }
    else if (finder->editableTime())
    {
        snprintf(fileAttr, sizeof(fileAttr), "%02d/%02d/%02d/%02d/%02d  ",
                 (timestamp->tm_year + 10000) % 100, timestamp->tm_mon + 1, timestamp->tm_mday,
                 timestamp->tm_hour, timestamp->tm_min);
    }
    else
    {
        snprintf(fileAttr, sizeof(fileAttr), "%2d/%02d/%02d  %2d:%02d%c  ",
                 timestamp->tm_mon + 1, timestamp->tm_mday, (timestamp->tm_year  + 10000) % 100,
                 timestamp->tm_hour < 13 && timestamp->tm_hour != 0 ?
                  timestamp->tm_hour : abs(timestamp->tm_hour - 12),
                 timestamp->tm_min, (timestamp->tm_hour < 12 || timestamp->tm_hour == 24) ? 'a' : 'p');
    }

    // this is the first part of the return value. Copy to the result buffer so we can
    // reuse the buffer
    foundFileLine = fileAttr;

    // now the size information
    if (finder->longSize())
    {
        snprintf(fileAttr, sizeof(fileAttr), "%20jd  ", (intmax_t)attributes.findFileData.st_size);
    }
    else
    {
        if (attributes.findFileData.st_size > 9999999999)
        {
            attributes.findFileData.st_size = 9999999999;
        }
        snprintf(fileAttr, sizeof(fileAttr), "%10jd  ", (intmax_t)attributes.findFileData.st_size);
    }

    // the order is time, size, attributes
    foundFileLine += fileAttr;

    char tp = typeOfEntry(attributes.findFileData.st_mode);

    mode_t st_mode = attributes.findFileData.st_mode;

    // SUID       If set, then replaces "x" in the owner permissions to "s",
    // if owner has execute permissions, or to "S" otherwise. Examples:
    // -rws------ both owner execute and SUID are set
    // -r-S------ SUID is set, but owner execute is not set

    // SGID       If set, then replaces "x" in the group permissions to "s",
    // if group has execute permissions, or to "S" otherwise. Examples:
    // -rwxrws--- both group execute and SGID are set
    // -rwxr-S--- SGID is set, but group execute is not set

    // Sticky  If set, then replaces "x" in the others permissions to "t",
    // if others have execute permissions, or to "T" otherwise. Examples:
    // -rwxrwxrwt both others execute and sticky bit are set
    // -rwxrwxr-T sticky bit is set, but others execute is not set
    snprintf(fileAttr, sizeof(fileAttr), "%c%c%c%c%c%c%c%c%c%c  ",
             tp,
             (S_IRUSR & st_mode) ? 'r' : '-',
             (S_IWUSR & st_mode) ? 'w' : '-',
             (S_ISUID & st_mode) ? (S_IXUSR & st_mode ? 's' : 'S') : (S_IXUSR & st_mode ? 'x' : '-'),
             (S_IRGRP & st_mode) ? 'r' : '-',
             (S_IWGRP & st_mode) ? 'w' : '-',
             (S_ISGID & st_mode) ? (S_IXGRP & st_mode ? 's' : 'S') : (S_IXGRP & st_mode ? 'x' : '-'),
             (S_IROTH & st_mode) ? 'r' : '-',
             (S_IWOTH & st_mode) ? 'w' : '-',
             (S_ISVTX & st_mode) ? (S_IXOTH & st_mode ? 't' : 'T') : (S_IXOTH & st_mode ? 'x' : '-'));

    // add on this section
    foundFileLine += fileAttr;
}


/**
 * Checks if this file should be part of the included result and adds it to the result set
 * if it should be returned.
 *
 * @param attributes The file attributes for the file we're checking.
 */
void TreeFinder::checkFile(SysFileIterator::FileAttributes &attributes)
{

    // we have a directory, if we're not returning directories, we're done.
    // otherwise, we need to perform additional name checks
    if (S_ISDIR(attributes.findFileData.st_mode))
    {
        if (!options[DO_DIRS])
        {
            return;
        }
    }
    else
    {
        // not a directory...if not looking for files, we're done
        if (!options[DO_FILES])
        {
            return;
        }
    }

#if defined(ORX_WASM)
    // a host whose file names are its own (Windows): its attributes
    if (hostFileNames() != NULL)
    {
        checkHostFile(attributes);
        return;
    }
#endif

    // if only the name is requested, create a string object and set the
    // stem varaiable
    if (nameOnly())
    {
        addResult(foundFile);
        return;
    }

    // format all of the attributes and add them to the foundFile result
    formatFileAttributes(this, foundFileLine, attributes);

    // and finally add on the file name
    foundFileLine += foundFile;

    // add this to the stem
    addResult(foundFileLine);
}


#if defined(ORX_WASM)
// the attributes of SysFileTree's column and masks, in their order
static const char *hostAttributeNames[] = { "archive", "directory", "hidden", "read-only", "system" };

/**
 * A file's attributes in SysFileTree's column (ADHRS): its letter, '-', or
 * '?' when the host cannot tell.  Whether it is a directory comes from its
 * mode, and so does read-only when the host cannot tell.
 *
 * @param attr   The five characters and a NUL.
 * @param bits   The host's attributes (ORX_WASM_ATTRIBUTE_*), or -1.
 * @param mode   The file's mode.
 */
static void hostAttributeColumn(char *attr, int bits, mode_t mode)
{
    bool known = bits >= 0;
    attr[0] = !known ? '?' : (bits & ORX_WASM_ATTRIBUTE_ARCHIVE) ? 'A' : '-';
    attr[1] = S_ISDIR(mode) ? 'D' : '-';
    attr[2] = !known ? '?' : (bits & ORX_WASM_ATTRIBUTE_HIDDEN) ? 'H' : '-';
    attr[3] = (known ? (bits & ORX_WASM_ATTRIBUTE_READONLY) != 0 : (mode & S_IWUSR) == 0) ? 'R' : '-';
    attr[4] = !known ? '?' : (bits & ORX_WASM_ATTRIBUTE_SYSTEM) ? 'S' : '-';
    attr[5] = '\0';
}


/**
 * SysFileTree on a host whose files have Windows' attributes (archive,
 * hidden, read-only, system, from the host: SysFileSystemHosted.hpp), as
 * ooRexx for Windows does it: the mask selects by them, the new mask sets
 * them, and the column shows them.  What the host cannot tell is not taken
 * as "off": a mask that asks about it raises an error, and the column shows
 * '?'.
 *
 * @param attributes The file attributes for the file we're checking.
 */
void TreeFinder::checkHostFile(SysFileIterator::FileAttributes &attributes)
{
    HostFileNames *names = hostFileNames();
    mode_t mode = attributes.findFileData.st_mode;
    int bits = names->attributes(foundFile);
    char attr[6];
    hostAttributeColumn(attr, bits, mode);

    // the mask: an attribute it asks about must be known
    if (!acceptAll())
    {
        for (int i = AttributeMask::Archive; i <= AttributeMask::System; i++)
        {
            AttributeMask::AttributeType type = (AttributeMask::AttributeType)i;
            if (targetAttributes.isIgnored(type))
            {
                continue;
            }
            if (attr[i] == '?')
            {
                hostAttributeError(i, false);
            }
            if (!targetAttributes.isSelected(type, attr[i] != '-'))
            {
                return;
            }
        }
    }

    // the new mask (not the directory attribute, which cannot be set): the
    // attributes it leaves as they are must be known too
    if (!newAttributes.noNewSettings())
    {
        static const int bit[] = { ORX_WASM_ATTRIBUTE_ARCHIVE, 0, ORX_WASM_ATTRIBUTE_HIDDEN,
                                   ORX_WASM_ATTRIBUTE_READONLY, ORX_WASM_ATTRIBUTE_SYSTEM };
        int merged = bits;
        for (int i = AttributeMask::Archive; i <= AttributeMask::System; i++)
        {
            AttributeMask::AttributeType type = (AttributeMask::AttributeType)i;
            if (bit[i] == 0 || newAttributes.isIgnored(type))
            {
                continue;
            }
            if (bits < 0)
            {
                hostAttributeError(i, true);
            }
            merged = newAttributes.isOn(type) ? (merged | bit[i]) : (merged & ~bit[i]);
        }
        if (bits >= 0 && merged != bits)
        {
            int set = names->setAttributes(foundFile, merged);
            if (set < 0)
            {
                // the first attribute that would change
                int i = AttributeMask::Archive;
                while (bit[i] == 0 || ((merged ^ bits) & bit[i]) == 0)
                {
                    i++;
                }
                hostAttributeError(i, true);
            }
            if (set > 0)
            {
                // as natively, what the file has now
                names->forgetAttributes();
                hostAttributeColumn(attr, names->attributes(foundFile), mode);
            }
        }
    }

    if (nameOnly())
    {
        addResult(foundFile);
        return;
    }

    // the time and the size as on Unix, then this column instead of the mode
    formatFileAttributes(this, foundFileLine, attributes);
    foundFileLine.truncate(foundFileLine.length() - 12);
    foundFileLine += attr;
    foundFileLine += "  ";
    foundFileLine += foundFile;
    addResult(foundFileLine);
}


/**
 * An attribute of the found file that the host cannot tell, or set.
 *
 * @param attribute Its position in SysFileTree's masks.
 * @param set       Whether it was to be set.
 */
void TreeFinder::hostAttributeError(int attribute, bool set)
{
    context->ThrowException2(set ? Rexx_Error_System_service_attribute_not_set : Rexx_Error_System_service_attribute_unknown,
        context->String(hostAttributeNames[attribute]), context->String(foundFile));
}
#endif


/**
 * Platform-specific TreeFinder method for locating the end of the
 * fileSpec directory
 *
 * @return The position of the end of the directory. -1 indicates the file spec
 *         does not contain a directory.
 */
int TreeFinder::findDirectoryEnd()
{
    // Get the maximum position of the last '\'
    int lastSlashPos = (int)fileSpec.length() - 1;

    // Step back through fileSpec until at its beginning or at a '/' character
    while (lastSlashPos >= 0 && fileSpec.at(lastSlashPos) != '/')
    {
        --lastSlashPos;
    }

    return lastSlashPos;
}


/**
 * Perform any platform-specific fixup that might be required with
 * the supplied path.
 */
void TreeFinder::fixupFilePath()
{
#if defined(ORX_WASM)
    // a host whose file names are its own (Windows): the directory as ooRexx
    // for Windows gives it, _fullpath() in platform/windows/SysRexxUtil.cpp:
    // qualified, its . and .. resolved, but its case and 8.3 names as they
    // are written (not as the file system stores them, as qualify() gives
    // them)
    if (hostFileNames() != NULL)
    {
        RoutineFileNameBuffer fullPath(context, filePath.length() + 1);
        fullPath = filePath;
        if (SysFileSystem::canonicalizeName(fullPath))
        {
            // canonicalizeName() gives the drive in upper case
            // (as qualify() does); _fullpath() keeps it as written
            if (filePath.at(0) != '\0' && filePath.at(1) == ':' &&
                toupper((unsigned char)filePath.at(0)) == fullPath.at(0))
            {
                fullPath.at(0) = filePath.at(0);
            }
            filePath = fullPath;
        }
        filePath.addFinalPathDelimiter();
        return;
    }
#endif

    // now go resolve current directories, userid, etc. to get a fully
    // qualified name
    RoutineQualifiedName qualifiedName(context, filePath);

    filePath = (const char *)qualifiedName;
    // make sure this is terminated with a path delimiter
    filePath.addFinalPathDelimiter();
}


/**********************************************************************
* Function:  SysCls                                                   *
*                                                                     *
* Syntax:    call SysCls                                              *
*                                                                     *
* Return:    NO_UTIL_ERROR - Successful.                              *
**********************************************************************/
RexxRoutine0(int, SysCls)
{
#if defined(ORX_WASM)
    if (hostRexxUtil() != NULL)
    {
        return hostRexxUtil()->clearScreen();
    }
#endif
    return system("clear");
}


/**
 * SysMkDir creates a directory.  No intermediate directories are created.
 *
 * @param path       The directory path.
 * @param mode       Optional file mode.  Valid values are 0 .. 511.
 *
 * @return zero if the directory was created successfully, else errno.
 */
RexxRoutine2(int, SysMkDir, CSTRING, path, OPTIONAL_int32_t, mode)
{
    RoutineQualifiedName qualifiedName(context, path);

    // Create the directory.  By default, we create with all mode bits set,
    // but the directory will always be created with the restrictions
    // specified with the umask command.
    if (argumentOmitted(2))
    {
        mode = S_IRWXU | S_IRWXG | S_IRWXO;
    }
    return mkdir(qualifiedName, mode) == 0 ? 0 : fileSystemError(errno, qualifiedName);
}


/*************************************************************************
* Function:  SysVersion                                                  *
*                                                                        *
* Syntax:    call SysVersion                                             *
*                                                                        *
* Return:    Operating System name (LINUX/AIX/WINDOWS) and Version       *
*************************************************************************/
RexxRoutine0(RexxStringObject, SysVersion)
{
#if defined(ORX_WASM)
    // WebAssembly: the host says what the program can reach (SysWasmHost.hpp);
    // without an answer, what the C library's uname() says
    char hostVersion[256];
    if (orxWasmHostInfo != NULL && orxWasmHostInfo("sysversion", hostVersion, sizeof(hostVersion)) == 1 &&
        hostVersion[0] != '\0')
    {
        return context->NewStringFromAsciiz(hostVersion);
    }
#endif
    struct utsname info;                 /* info structur              */

    if (uname(&info) < 0)
    {                     /* if no info stored          */
        context->InvalidRoutine();
        return NULLOBJECT;
    }

    char retstr[256];

    snprintf(retstr, sizeof(retstr), "%s %s", info.sysname, info.release);
    return context->NewStringFromAsciiz(retstr);
}


// macOS doesn't support any of the sem_xxx functions
#if !defined __APPLE__

/*************************************************************************
* Semaphore data struct                                                  *
*************************************************************************/

typedef struct RxSemData
{
     bool          named;               /* Named semaphore?           */
     sem_t *handle;              /* Semaphore pointer          */
     struct RxSemData *next;     /* next live semaphore        */
} RXSEMDATA;


/*************************************************************************
* The handle a program gets is the address of its RXSEMDATA.  A handle   *
* that was closed, rounded by arithmetic or made up would be used as an  *
* address and crash, so every live semaphore is kept in a list, and a    *
* handle is only used if it is one of them (the list is searched by      *
* value, a handle is never dereferenced before it is found).             *
*************************************************************************/

static RXSEMDATA *liveSemaphores = NULL;
static pthread_mutex_t liveSemaphoresLock = PTHREAD_MUTEX_INITIALIZER;


/**
 * Add a newly created or opened semaphore to the live list.
 *
 * @param semdata The semaphore data.
 *
 * @return The handle to give back to the program.
 */
static uintptr_t registerSemaphore(RXSEMDATA *semdata)
{
    pthread_mutex_lock(&liveSemaphoresLock);
    semdata->next = liveSemaphores;
    liveSemaphores = semdata;
    pthread_mutex_unlock(&liveSemaphoresLock);
    return (uintptr_t)semdata;
}


/**
 * Find a live semaphore by its handle.  The caller must hold
 * liveSemaphoresLock.
 *
 * @param vhandle The handle given by the program.
 *
 * @return The semaphore data, or NULL if the handle names no live semaphore.
 */
static RXSEMDATA *findSemaphoreLocked(uintptr_t vhandle)
{
    for (RXSEMDATA *semdata = liveSemaphores; semdata != NULL; semdata = semdata->next)
    {
        if ((uintptr_t)semdata == vhandle)
        {
            return semdata;
        }
    }
    return NULL;
}


/**
 * Find a live semaphore by its handle.
 *
 * @param vhandle The handle given by the program.
 *
 * @return The semaphore data, or NULL if the handle names no live semaphore.
 */
static RXSEMDATA *findSemaphore(uintptr_t vhandle)
{
    pthread_mutex_lock(&liveSemaphoresLock);
    RXSEMDATA *semdata = findSemaphoreLocked(vhandle);
    pthread_mutex_unlock(&liveSemaphoresLock);
    return semdata;
}


/**
 * Close a semaphore and, if that worked, remove it from the live list and
 * free it.  Shared by SysCloseEventSem and SysCloseMutexSem.
 *
 * @param vhandle The handle given by the program.
 *
 * @return 0, 6 if the handle names no live semaphore, or 102.
 */
static int closeSemaphore(uintptr_t vhandle)
{
    pthread_mutex_lock(&liveSemaphoresLock);
    RXSEMDATA *semdata = findSemaphoreLocked(vhandle);
    if (semdata == NULL)
    {
        pthread_mutex_unlock(&liveSemaphoresLock);
        return 6;
    }

    // an unnamed semaphore is destroyed, a named one is closed
    int rc = semdata->named ? sem_close(semdata->handle) : sem_destroy(semdata->handle);
    if (rc != 0)
    {
        int error = errno;
        pthread_mutex_unlock(&liveSemaphoresLock);
        return error == EINVAL ? 6 : 102;
    }

    // unchain it
    RXSEMDATA **link = &liveSemaphores;
    while (*link != semdata)
    {
        link = &(*link)->next;
    }
    *link = semdata->next;
    pthread_mutex_unlock(&liveSemaphoresLock);

    if (!semdata->named)
    {
        // the sem_t of an unnamed semaphore was allocated by us
        free(semdata->handle);
    }
    free(semdata);
    return 0;
}


/*************************************************************************
* Function:  SysCreateEventSem                                           *
*                                                                        *
* Syntax:    handle = SysCreateEventSem(<name>)                          *
*                                                                        *
* Params:    name  - optional name for a event semaphore                 *
*                                                                        *
* Return:    handle - token used as a event sem handle for               *
*                     SysPostEventSem, SysClearEventSem,                 *
*                     SysCloseEventSem, and SysOpenEventSem              *
*            '' - Empty string in case of any error                      *
*************************************************************************/

RexxRoutine2(RexxObjectPtr, SysCreateEventSem, OPTIONAL_CSTRING, name, OPTIONAL_CSTRING, reset)
{
    RXSEMDATA *semdata;
    int rc;

    // Note that the reset arg has no meaning on Unix/Linux and is unused.
    semdata = (RXSEMDATA *)malloc(sizeof(RXSEMDATA));
    if (semdata == NULL)
    {
        return context->String("");
    }
    if (name == NULL)
    {
        /* this is an unnamed semaphore */
        semdata->handle = (sem_t *)malloc(sizeof(sem_t));
        rc = semdata->handle == NULL ? -1 : sem_init(semdata->handle, 0, 0);
        if (rc == -1)
        {
            free(semdata->handle);
            free(semdata);
            return context->String("");
        }
        semdata->named = false;
    }
    else
    {
        /* this is a named semaphore */
        semdata->handle = sem_open(name, (O_CREAT | O_EXCL), (S_IRWXU | S_IRWXG), 0);
        if (semdata->handle == SEM_FAILED)
        {
            free(semdata);
            return context->String("");
        }
        semdata->named = true;
    }
    return context->Uintptr(registerSemaphore(semdata));
}


/*************************************************************************
* Function:  SysOpenEventSem                                             *
*                                                                        *
* Syntax:    result = SysOpenEventSem(handle)                            *
*                                                                        *
* Params:    handle - token returned from SysCreateEventSem              *
*                                                                        *
* Return:    result - return code from DosOpenEventSem                   *
*************************************************************************/
RexxRoutine1(uintptr_t, SysOpenEventSem, CSTRING, name)
{
    RXSEMDATA *semdata;

    semdata = (RXSEMDATA *)malloc(sizeof(RXSEMDATA));
    if (semdata == NULL)
    {
        return 0;
    }
    semdata->handle = sem_open(name, 0);
    if (semdata->handle == SEM_FAILED)
    {
        free(semdata);
        return 0;
    }
    semdata->named = true;
    return registerSemaphore(semdata);
}


/*************************************************************************
* Function:  SysResetEventSem                                            *
*                                                                        *
* Syntax:    result = SysResetEventSem(handle)                           *
*                                                                        *
* Params:    handle - token returned from SysCreateEventSem              *
*                                                                        *
* Return:    result - return code from DosResetEventSem                  *
*************************************************************************/

RexxRoutine1(int, SysResetEventSem, uintptr_t, vhandle)
{
    RXSEMDATA *semdata = findSemaphore(vhandle);
    if (semdata == NULL)
    {
        return 6;
    }

    // take back all posts.  Don't initialize the semaphore again: another
    // thread may be waiting for it, and would miss all posts from then on.
    while (sem_trywait(semdata->handle) == 0 || errno == EINTR)
    {
    }
    return 0;
}


/*************************************************************************
* Function:  SysPostEventSem                                             *
*                                                                        *
* Syntax:    result = SysPostEventSem(handle)                            *
*                                                                        *
* Params:    handle - token returned from SysCreateEventSem              *
*                                                                        *
* Return:    result - return code from DosPostEventSem                   *
*************************************************************************/

RexxRoutine1(int, SysPostEventSem, uintptr_t, vhandle)
{
    RXSEMDATA *semdata = findSemaphore(vhandle);
    if (semdata == NULL)
    {
        return 6;
    }
    int rc;

    rc = sem_post(semdata->handle);
    if (rc)
    {
        return 6;
    }
    return 0;
}


/*************************************************************************
* Function:  SysCloseEventSem                                            *
*                                                                        *
* Syntax:    result = SysCloseEventSem(handle)                           *
*                                                                        *
* Params:    handle - token returned from SysCreateEventSem              *
*                                                                        *
* Return:    result - return code from DosCloseEventSem                  *
*************************************************************************/

RexxRoutine1(int, SysCloseEventSem, uintptr_t, vhandle)
{
    return closeSemaphore(vhandle);
}


#define SEM_WAIT_PERIOD 100 /* POSIX says this should be 10ms */


/*************************************************************************
* Function:  SysWaitEventSem                                             *
*                                                                        *
* Syntax:    result = SysWaitEventSem(handle, <timeout>)                 *
*                                                                        *
* Params:    handle - token returned from SysWaitEventSem                *
*                                                                        *
* Return:    result - return code from DosWaitEventSem                   *
*************************************************************************/

RexxRoutine2(int, SysWaitEventSem, uintptr_t, vhandle, OPTIONAL_int, timeout)
{
    RXSEMDATA *semdata = findSemaphore(vhandle);
    if (semdata == NULL)
    {
        return 6;
    }
    int rc = 0;

    if (timeout != 0)
    {
        /* this looping construct will cause us to wait longer than the */
        /* specified timeout due to the latency involved in the loop,   */
        /* but that cannot be helped                                    */
        while (timeout > 0)
        {
            rc = sem_trywait(semdata->handle);
            if (rc == 0)
            {
                break;
            }
            if (usleep(SEM_WAIT_PERIOD * 1000) == 0)
            {
                timeout -= SEM_WAIT_PERIOD;
            }
        }
    }
    else
    {
        rc = sem_wait(semdata->handle);
    }
    if (rc)
    {
        if (errno == EAGAIN)
        {
            return 121;
        }
        else if (errno == EINVAL)
        {
            return 6;
        }
    }
    return 0;
}


/*************************************************************************
* Function:  SysCreateMutexSem                                           *
*                                                                        *
* Syntax:    handle = SysCreateMutexSem(<name>)                          *
*                                                                        *
* Params:    name  - optional name for a event semaphore                 *
*                                                                        *
* Return:    handle - token used as a event sem handle for               *
*                     SysPostEventSem, SysClearEventSem,                 *
*                     SysCloseEventSem, and SysOpenEventSem              *
*            '' - Empty string in case of any error                      *
*************************************************************************/

RexxRoutine1(RexxObjectPtr, SysCreateMutexSem, OPTIONAL_CSTRING, name)
{
    RXSEMDATA *semdata;
    int rc;

    semdata = (RXSEMDATA *)malloc(sizeof(RXSEMDATA));
    if (semdata == NULL)
    {
        return context->String("");
    }
    // an omitted name (NULL) means an unnamed semaphore, as an empty one does
    if (name == NULL || strlen(name) == 0)
    {
        /* this is an unnamed semaphore */
        semdata->handle = (sem_t *)malloc(sizeof(sem_t));
        rc = semdata->handle == NULL ? -1 : sem_init(semdata->handle, 0, 0);
        if (rc == -1)
        {
            free(semdata->handle);
            free(semdata);
            return context->String("");
        }
        semdata->named = false;
    }
    else
    {
        /* this is a named semaphore */
        semdata->handle = sem_open(name, (O_CREAT | O_EXCL), (S_IRWXU | S_IRWXG), 0);
        if (semdata->handle == SEM_FAILED)
        {
            free(semdata);
            return context->String("");
        }
        semdata->named = true;
    }
    rc = sem_post(semdata->handle);
    return context->Uintptr(registerSemaphore(semdata));
}


/*************************************************************************
* Function:  SysOpenMutexSem                                             *
*                                                                        *
* Syntax:    result = SysOpenMutexSem(handle)                            *
*                                                                        *
* Params:    handle - token returned from SysCreateMutexSem              *
*                                                                        *
* Return:    result - return code from DosOpenEventSem                   *
*************************************************************************/

RexxRoutine1(uintptr_t, SysOpenMutexSem, CSTRING, name)
{
    RXSEMDATA *semdata;

    semdata = (RXSEMDATA *)malloc(sizeof(RXSEMDATA));
    if (semdata == NULL)
    {
        return 0;
    }
    semdata->handle = sem_open(name, 0);
    if (semdata->handle == SEM_FAILED)
    {
        free(semdata);
        return 0;
    }
    semdata->named = true;
    return registerSemaphore(semdata);
}


/*************************************************************************
* Function:  SysRequestMutexSem                                          *
*                                                                        *
* Syntax:    result = SysRequestMutexSem(handle, <timeout>)              *
*                                                                        *
* Params:    handle - token returned from SysRequestMutexSem             *
*                                                                        *
* Return:    result - return code from DosWaitEventSem                   *
*************************************************************************/

RexxRoutine2(int, SysRequestMutexSem, uintptr_t, vhandle, OPTIONAL_int, timeout)
{
    RXSEMDATA *semdata = findSemaphore(vhandle);
    if (semdata == NULL)
    {
        return 6;
    }
    int rc = 0;

    if (timeout != 0)
    {
        /* this looping construct will cause us to wait longer than the */
        /* specified timeout due to the latency involved in the loop,   */
        /* but that cannot be helped                                    */
        while (timeout > 0)
        {
            rc = sem_trywait(semdata->handle);
            if (rc == 0)
            {
                break;
            }
            if (usleep(SEM_WAIT_PERIOD * 1000) == 0)
            {
                timeout -= SEM_WAIT_PERIOD;
            }
        }
    }
    else
    {
        rc = sem_wait(semdata->handle);
    }
    if (rc)
    {
        if (errno == EAGAIN)
        {
            return 121;
        }
        else if (errno == EINVAL)
        {
            return 6;
        }
    }
    return 0;
}


/*************************************************************************
* Function:  SysReleaseMutexSem                                          *
*                                                                        *
* Syntax:    result = SysReleaseMutexSem(handle)                         *
*                                                                        *
* Params:    handle - token returned from SysCreateMutexSem              *
*                                                                        *
* Return:    result - return code from DosCloseEventSem                  *
*************************************************************************/

RexxRoutine1(int, SysReleaseMutexSem, uintptr_t, vhandle)
{
    RXSEMDATA *semdata = findSemaphore(vhandle);
    if (semdata == NULL)
    {
        return 6;
    }
    int rc;
    int val;

    rc = sem_getvalue(semdata->handle, &val);
    if (rc)
    {
        if (errno == EINVAL)
        {
            return 6;
        }
        else
        {
            return 288;
        }
    }
    if (val == 0)
    {
        rc = sem_post(semdata->handle);
        if (rc)
        {
            return 6;
        }
    }
    return 0;

}


/*************************************************************************
* Function:  SysCloseMutexSem                                            *
*                                                                        *
* Syntax:    result = SysCloseMutexSem(handle)                           *
*                                                                        *
* Params:    handle - token returned from SysCreateMutexSem              *
*                                                                        *
* Return:    result - return code from DosCloseEventSem                  *
*************************************************************************/

RexxRoutine1(int, SysCloseMutexSem, uintptr_t, vhandle)
{
    return closeSemaphore(vhandle);
}

// macOS doesn't support above sem_xxx functions
#endif


/*************************************************************************
* Function:  SysSetPriority                                              *
*                                                                        *
* Syntax:    result = SysSetPriority([cls], prio)                        *
*                                                                        *
* Params:    cls    - ignored                                            *
*            prio   - scheduling priority -19 to 20 (negative "nice")    *
*                     (lower to higher priority)                         *
* Return:    0    success                                                *
*            >0   errno from setpriority() failure                       *
*                                                                        *
*************************************************************************/
#if defined(ORX_WASM)
// the arguments are the host's, if its system is its own (a Windows host: the
// class and the level of SysSetPriority() on Windows)
RexxRoutine2(int, SysSetPriority, OPTIONAL_RexxObjectPtr, cls, RexxObjectPtr, prioArg)
{
    if (hostRexxUtil() != NULL)
    {
        return hostRexxUtil()->setPriority(context, cls, prioArg);
    }
    int32_t prio = 0;
    int32_t ignored;
    for (int position = 1; position <= 2; position++)
    {
        RexxObjectPtr arg = position == 1 ? cls : prioArg;
        if (arg != NULLOBJECT && !context->Int32(arg, position == 1 ? &ignored : &prio))
        {
            context->RaiseException(Rexx_Error_Invalid_argument_range,
                context->ArrayOfFour(context->WholeNumber(position), context->Int32ToObject(INT32_MIN),
                                     context->Int32ToObject(INT32_MAX), arg));
            return 0;
        }
    }
#else
RexxRoutine2(int, SysSetPriority, OPTIONAL_int32_t, cls, int32_t, prio)
{
#endif
    // priority is the negated prio argument
    return setpriority(PRIO_PROCESS, 0, -prio) == 0 ? 0 : HOST_ERRNO(errno);
}

#if defined( HAVE_CATOPEN ) && defined( __GLIBC__ )

#include <endian.h>

// the magic number of a GNU C library message catalog
#define GLIBC_CATALOG_MAGIC 0x960408deU

/**
 * Test whether a file that is a GNU C library message catalog, by its
 * magic number, has a header and tables that fit in the file.  The library
 * reads such a catalog without these checks, in catopen() and in catgets():
 * a table with no buckets ends in a division by zero, and a table or a
 * message that is not in the file in a read outside of the mapped file.
 *
 * The layout is three 32-bit words (magic number, buckets per plane,
 * planes), two copies of the table (little endian first, big endian second;
 * each entry is set, message number and offset of the message), and the
 * messages, each ended by a null character.
 *
 * @param name   The name of the catalog file.
 *
 * @return false if the file is a catalog that cannot be used.  true in any
 *         other case, including a file that cannot be read or that is not
 *         a catalog: catopen() handles those.
 */
static bool isUsableCatalog(const char *name)
{
    int fd = open(name, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
    {
        return true;
    }

    bool usable = true;
    uint32_t *table = NULL;
    struct stat64 info;
    uint32_t header[3];

    if (fstat64(fd, &info) == 0 && S_ISREG(info.st_mode) &&
        pread(fd, header, sizeof(header), 0) == (ssize_t)sizeof(header) &&
        (header[0] == GLIBC_CATALOG_MAGIC || header[0] == __builtin_bswap32(GLIBC_CATALOG_MAGIC)))
    {
        // this is a catalog: from here on, anything wrong makes it unusable
        usable = false;

        bool swapped = header[0] != GLIBC_CATALOG_MAGIC;
        uint64_t fileSize = (uint64_t)info.st_size;
        uint64_t planeSize = swapped ? __builtin_bswap32(header[1]) : header[1];
        uint64_t planeDepth = swapped ? __builtin_bswap32(header[2]) : header[2];
        // each entry of a table is three words, and there are two tables
        const uint64_t entrySize = 3 * sizeof(uint32_t);

        // both tables, and one character of messages at least, must fit
        // (tested by division, as the product can overflow)
        if (planeSize != 0 && planeDepth != 0 &&
            planeSize <= (fileSize - sizeof(header)) / (2 * entrySize) / planeDepth)
        {
            uint64_t entries = planeSize * planeDepth;
            uint64_t tableSize = entries * entrySize;
            uint64_t messagesSize = fileSize - sizeof(header) - 2 * tableSize;
            // the library uses the table in the byte order of the machine
            off_t tableOffset = sizeof(header) + (__BYTE_ORDER == __LITTLE_ENDIAN ? 0 : tableSize);
            char last;

            table = (uint32_t *)malloc(tableSize);
            // the last message must be ended, and no offset may point
            // after the end of the file
            if (messagesSize > 0 && table != NULL &&
                pread(fd, &last, 1, (off_t)(fileSize - 1)) == 1 && last == '\0' &&
                pread(fd, table, tableSize, tableOffset) == (ssize_t)tableSize)
            {
                usable = true;
                for (uint64_t i = 0; i < entries; i++)
                {
                    if (table[i * 3 + 2] >= messagesSize)
                    {
                        usable = false;
                        break;
                    }
                }
            }
        }
    }

    free(table);
    close(fd);
    return usable;
}
#endif


/**
 * Retrieve an error message from the repository
 *
 * @param repository The named repository (can be null, which means retrieve the rexx error message)
 * @param setnum     The setnumber in the catalog to use
 * @param msgnum     The target message number
 *
 * @return The error message text or NULL if not found.
 */
char* getErrorMessage(const char *repository, int setnum, int msgnum)
{
    // if this is the default or explicitly "rexx.cat", then we retrieve this
    // directly from the interpreter
    if (repository == NULL || strcmp(repository, REXXMESSAGEFILE) == 0)
    {
        const char *msg = (setnum == 1) ? RexxGetErrorMessageByNumber(msgnum): NULL;
        if (msg == NULL)
        {
            msg = "Error: Message not found";
        }
        return strdup(msg);
    }
#if defined(ORX_WASM)
    // the C libraries of WebAssembly do not read message catalogs
    char *text = NULL;
    switch (readCatalogMessage(repository, setnum, msgnum, &text))
    {
        case CATALOG_MESSAGE:
            // an empty message is as none
            if (text != NULL && *text != '\0')
            {
                return text;
            }
            free(text);
            return strdup("Error: Message not found");
        case CATALOG_NO_MESSAGE:
            return strdup("Error: Message not found");
        case CATALOG_INVALID:
            return strdup("Error: Invalid message catalog");
        default:
            return strdup("Error: Message catalog not found");
    }
#elif defined( HAVE_CATOPEN )

    // if name doesn't contain a '/' catopen() will search along NLSPATH
    // NLSPATH may contain both %N, which is replaced by the specified
    // catalog name, and %L, which is replaced by the LANG variable.
    nl_catd catalog;                     // catalog handle

#if defined( __GLIBC__ )
    // a name with a '/' is the file that catopen() will open: the C library
    // crashes on a damaged catalog, so look at the file first
    if (strchr(repository, '/') != NULL && !isUsableCatalog(repository))
    {
        return strdup("Error: Invalid message catalog");
    }
#endif

    if ((catalog = catopen(repository, 0)) == (nl_catd)-1)
    {
        return strdup("Error: Message catalog not found");
    }

    char *msg = catgets(catalog, setnum, (int)msgnum, "");
    if (*msg == '\0')
    {
        msg = strdup(errno == EBADF ? "Error: Invalid message catalog" : "Error: Message not found");
    }
    else
    {
        // catgets returns the message in an internal buffer
        // we need to copy it before closing the catalog
        msg = strdup(msg);
    }
    catclose(catalog);                   // close the catalog

    return msg;                          // return the message or our error

#else
    // if no catalog support, we just return an error message
    return strdup("Error: Message catalog (catopen) not supported");
#endif
}


/*************************************************************************
* Function:  SysGetMessage                                               *
*                                                                        *
* Syntax:    call SysGetMessage msgnum [,file] [,str1]...[,str9]         *
*                                                                        *
* Params:    file           - Name of message file to get message from.  *
*                              Default is OSO001.MSG.                    *
*            msgnum         - Number of message being queried.           *
*            str1 ... str9  - Insertion strings.  For messages which     *
*                              contain %1, %2, etc, the str1, str2, etc  *
*                              strings will be inserted (if given).      *
*                                                                        *
* Return:    The message with the inserted strings (if given).           *
* Note:      The set number ist always 1.
*************************************************************************/
RexxRoutine3(RexxStringObject, SysGetMessage, positive_wholenumber_t, msgnum, OPTIONAL_CSTRING, msgfile, ARGLIST, args)
{
    // this always uses one for the set number
    AutoFree message = getErrorMessage(msgfile, 1, msgnum);

    // go format the message with the substitutions.
    return formatMessage(context, message, args, 3);
}



/*************************************************************************
* Function:  SysGetMessageX                                              *
*                                                                        *
* Syntax:    call SysGetMessageX setnum, msgnum [,file] [,str1]...[,str9]*
*                                                                        *
* Params:    file           - Name of message file to get message from.  *
*                              Default is OSO001.MSG.                    *
*            msgnum         - Number of message being queried.           *
*            str1 ... str9  - Insertion strings.  For messages which     *
*                              contain %1, %2, etc, the str1, str2, etc  *
*                              strings will be inserted (if given).      *
*            setnum         - set number in the catalog                  *
*                                                                        *
* Return:    The message with the inserted strings (if given).           *
* Note:      This is a special Unix only version of SysGetMessage which  *
*            supports the selection of a set in the msg catalog.         *
*************************************************************************/

RexxRoutine4(RexxStringObject, SysGetMessageX, positive_wholenumber_t, setnum, positive_wholenumber_t, msgnum, OPTIONAL_CSTRING, msgfile, ARGLIST, args)
{
    // this always uses one for the set number
    AutoFree message = getErrorMessage(msgfile, (int)setnum, (int)msgnum);

    // go format the message with the substitutions.
    return formatMessage(context, message, args, 4);
}


/*************************************************************************
* Function:  SysGetKey                                                   *
*                                                                        *
* Syntax:    call SysGetKey [echo]                                       *
*                                                                        *
* Params:    echo - Either of the following:                             *
*                    'ECHO'   - Echo the inputted key (default).         *
*                    'NOECHO' - Do not echo the inputted key.            *
*                                                                        *
* Return:    The key striked.                                            *
*************************************************************************/

RexxRoutine1(RexxStringObject, SysGetKey, OPTIONAL_CSTRING, echoArg)
{
    bool echo = true;                  /* Set to false if we         */

    if (echoArg != NULL)                  /* validate arguments         */
    {
        if (!strcasecmp(echoArg, "NOECHO"))
        {
            echo = false;
        }
        else if (strcasecmp(echoArg, "ECHO"))
        {
            invalidOptionException(context, "SysGetKey", "echo", "'ECHO' or 'NOECHO'", echoArg);
        }
    }

#if defined(ORX_WASM)
    // on a Windows host a key is what _getch() gives, as natively there: the
    // first part of an extended key (F1) is a null, which is no end of string
    if (hostFileNames() != NULL && orxWasmReadKey != NULL && isatty(STDIN_FILENO))
    {
        int key = orxWasmReadKey(echo ? 1 : 0);
        if (key >= 0)
        {
            char character = (char)key;
            return context->NewString(&character, 1);
        }
        if (key == -1)
        {
            return context->NullString();
        }
    }
#endif

    char buffer[4];

    getkey(buffer, echo);         /* call the complicated part  */
    return context->NewStringFromAsciiz(buffer);
}

/*************************************************************************
* Function:  SysFork                                                     *
*                                                                        *
* Description:   Function to migrate CREXX for AIX procedures.           *
*                                                                        *
* Syntax:    call SysFork()                                              *
*                                                                        *
* Return:    Process_ID   ( to parent child''s ID / to child the ID 0 )  *
*************************************************************************/

// (not in a WebAssembly build: a module cannot be copied as it runs)
#if !defined(ORX_WASM)
RexxRoutine0(int, SysFork)
{
    return fork();
}
#endif

/*************************************************************************
* Function:  SysWait                                                     *
*                                                                        *
* Description:   Function to migrate CREXX for AIX procedures.           *
*                                                                        *
* Syntax:    call SysWait()                                              *
*                                                                        *
* Return:    status of the child, as wait() gives it, or -1 if there is  *
*            no child to wait for                                        *
*************************************************************************/

// (not in a WebAssembly build, which has no child processes to wait for)
#if !defined(ORX_WASM)
RexxRoutine0(int, SysWait)
{
    int iStatus;
    // if wait() fails, it does not set the status
    if (wait(&iStatus) < 0)
    {
        return -1;
    }
    return iStatus;
}
#endif

/*************************************************************************
* Function:  SysCreatePipe                                               *
*                                                                        *
* Description:   Function to migrate CREXX for AIX procedures.           *
*                Function creates an unnamed pipe                        *
*                                                                        *
* Syntax:    call SysCreatePipe( Blocking | Nonblocking )                *
*                                                                        *
* Return:    'handle handle'     ( handle for read and handle for write )*
*************************************************************************/

RexxRoutine1(RexxStringObject, SysCreatePipe, OPTIONAL_CSTRING, blocking)
{
    int  iStatus;
    int  iaH[2];
    char cBlocking = 1;                       // default is blocking

    /* One arg, first char is 'b'?    */
    if (blocking != NULL)
    {
        if (blocking[0] == 'n' || blocking[0] == 'N')
        {
            cBlocking = 0;                         // non blocking needed
        }
        /* One arg, first char is 'n'?    */
        else if (blocking[0] != 'b' && blocking[0] != 'B')
        {
            invalidOptionException(context, "SysCreatePipe", "blocking", "'B' or 'N'", blocking);
        }
    }


    if (pipe(iaH))                             /* Create the pipe            */
    {
        perror("*** ERROR: Creating pipe");      /* pipe creation failed       */
        return context->NullString();
    }

    if (!cBlocking)                            /* Non-blocking?              */
    {
        /* Get file status flags ---------- */
        iStatus = fcntl(iaH[0], F_GETFL, NULL);
        iStatus |= O_NONBLOCK;                   /* Turn on NONBLOCK flag      */
        /* Does set work? ----------------- */
        if (fcntl(iaH[0], F_SETFL, iStatus) == -1)
        {
            perror("*** ERROR: Setting NONBLOCK flag");  /* No, tell user        */
            close(iaH[0]);
            close(iaH[1]);                /* Close pipes          */
            return context->NullString();
        }
    }

    char retstr[100];
    snprintf(retstr, sizeof(retstr), "%d %d", iaH[0], iaH[1]); /* Create return string */
    return context->NewStringFromAsciiz(retstr);
}


/*************************************************************************
* Function:  SysGetFileDateTime                                          *
*                                                                        *
* Syntax:    result = SysGetFileDateTime(filename [,timesel])            *
* Params:    filename - name of the file to query                        *
*            timesel  - What filetime to query: Access/Write             *
*                                                                        *
* Return:    -1 - file date/time query failed                            *
*            other - date and time as YYYY-MM-DD HH:MM:SS                *
*************************************************************************/

RexxRoutine2(RexxObjectPtr, SysGetFileDateTime, CSTRING, file, OPTIONAL_CSTRING, timesel)
{
    struct    stat64 buf;
    struct    tm *newtime;

    RoutineQualifiedName qualifiedName(context, file);

#if defined(ORX_WASM)
    // a host whose files also have a creation time
    if (hostRexxUtil() != NULL && timesel != NULL && (timesel[0] == 'c' || timesel[0] == 'C') &&
        strchr(hostRexxUtil()->timeSelectors(), 'C') != NULL)
    {
        long long created;
        if (orxWasmFileCreationTime(qualifiedName, &created) != 1)
        {
            return context->WholeNumber(-1);
        }
        time_t creation = (time_t)created;
        newtime = localtime(&creation);
        char creationTime[100];
        strftime(creationTime, sizeof(creationTime), "%Y-%m-%d %H:%M:%S", newtime);
        return context->NewStringFromAsciiz(creationTime);
    }
#endif
    if (timesel != NULL &&
        timesel[0] != 'a' && timesel[0] != 'A' &&
        timesel[0] != 'w' && timesel[0] != 'W')
    {
        invalidOptionException(context, "SysGetFileDateTime", "time selector", "'A' or 'W'", timesel);
    }

    if (stat64(qualifiedName, &buf) < 0)
    {
        return context->WholeNumber(-1);
    }

    if (timesel == NULL || timesel[0] == 'w' || timesel[0] == 'W')
    {
        // 'w' last modification, this is the default
        newtime = localtime(&(buf.st_mtime));
    }
    else
    {
        // 'a' last access
        newtime = localtime(&(buf.st_atime));
    }

    char retstr[100];

    snprintf(retstr, sizeof(retstr), "%4d-%02d-%02d %02d:%02d:%02d",
             newtime->tm_year + 1900,
             newtime->tm_mon + 1,
             newtime->tm_mday,
             newtime->tm_hour,
             newtime->tm_min,
             newtime->tm_sec);
    return context->NewStringFromAsciiz(retstr);
}


/*************************************************************************
* Function:  SysSetFileDateTime                                          *
*                                                                        *
* Syntax:    result = SysSetFileDateTime(filename [,newdate] [,newtime]) *
*                                                                        *
* Params:    filename - name of the file to update                       *
*            newdate  - new date to set in format YYYY-MM-DD (YYYY>1800) *
*            newtime  - new time to set in format HH:MM:SS               *
*                                                                        *
* Return:    0 - file date/time was updated correctly                    *
*            -1 - failure attribute update                               *
*************************************************************************/

RexxRoutine3(int, SysSetFileDateTime, CSTRING, filename, OPTIONAL_CSTRING, newdateSet, OPTIONAL_CSTRING, newtimeSet)
{
    struct utimbuf timebuf;
    struct tm *newtime;
    time_t ltime;
    struct stat64 buf;

    RoutineQualifiedName qualifiedName(context, filename);

    if (stat64(qualifiedName, &buf) < 0)
    {
        return -1;
    }

    // for all cases we need to keep access time as-is
    timebuf.actime = mktime(localtime(&(buf.st_atime)));

    if (newdateSet == NULL && newtimeSet == NULL)
    {
        time(&ltime);
        timebuf.modtime = ltime;
        return utime(qualifiedName, &timebuf) < 0 ? -1 : 0;
    }
    else
    {
        newtime = localtime(&(buf.st_mtime));
        if (newdateSet != NULL)
        {
            /* parse new date */
            if (sscanf(newdateSet, "%4d-%2d-%2d", &newtime->tm_year, &newtime->tm_mon, &newtime->tm_mday) != 3)
            {
                return -1;
            }
            newtime->tm_year -= 1900;
            newtime->tm_mon -= 1;
        }
        if (newtimeSet)
        {
            /* parse new time */
            if (sscanf(newtimeSet, "%2d:%2d:%2d", &newtime->tm_hour, &newtime->tm_min, &newtime->tm_sec) != 3)
            {
                return -1;
            }
        }
#if defined(ORX_WASM)
        // a host that does not take a date that does not exist
        if (hostRexxUtil() != NULL && !hostRexxUtil()->validTime(newtime))
        {
            return -1;
        }
#endif
        // mktime() should determine whether DST is in effect at the
        // specified time.
        newtime->tm_isdst = -1;

        ltime = mktime(newtime);
        timebuf.modtime = ltime;

        return utime(qualifiedName, &timebuf) < 0 ? -1 : 0;
    }
}


/**************************************************************************
* Function:  SysQueryProcess                                              *
*                                                                         *
* Params:    "PID"       - (default) returns current process ID           *
*    NEW:    "PPID"      -  returns parent of current process ID          *
*    NEW:    "PGID"      -  returns group ID of current process           *
*    NO      "TID"       -  returns current thread ID                     *
*    YES     "PPRIO"     -  returns current process priority              *
*    NO      "TPRIO"     -  returns current thread priority               *
*    YES     "PTIME"     -  returns current process times                 *
*    NO      "TTIME"     -  returns current thread times                  *
*    NEW:    "PMEM"      -  returns current process max memory size RSS   *
*    NEW:    "PSWAPS"    -  returns current process number of swaps out   *
*    NEW:    "PRCVDSIG"  -  returns current process received signals      *
***************************************************************************/

RexxRoutine1(RexxObjectPtr, SysQueryProcess, OPTIONAL_CSTRING, selector)
{
    unsigned int uiUsedCPUTime  = 0;
    unsigned int uiUsedCPUmsec  = 0;
    unsigned int uiUsedHours    = 0;
    unsigned int uiUsedMinutes  = 0;
    unsigned int uiUsedSeconds  = 0;
    char timebuf[40];
    int iRc = 0;

    if (selector == NULL || !strcasecmp(selector, "PID"))
    {
        return context->Int32ToObject(getpid());
    }
    else if (!strcasecmp(selector, "PPID"))
    {
        return context->Int32ToObject(getppid());
    }
    else if (!strcasecmp(selector, "PGID"))
    {
#if defined(ORX_WASM)
        // what the host does not tell is not answered
        pid_t group = getpgid(0);
        if (group == -1)
        {
            context->InvalidRoutine();
            return NULLOBJECT;
        }
        return context->Int32ToObject(group);
#else
        return context->Int32ToObject(getpgid(0));
#endif
    }
    else if (!strcasecmp(selector, "PPRIO"))
    {
#if defined(ORX_WASM)
        errno = 0;                     // -1 is a priority too
        int priority = getpriority(PRIO_PROCESS, 0);
        if (errno != 0)
        {
            context->InvalidRoutine();
            return NULLOBJECT;
        }
        if (hostRexxUtil() != NULL)
        {
            return context->String(hostRexxUtil()->priorityName(priority));
        }
        return context->Int32ToObject(priority);
#else
        return context->Int32ToObject(getpriority(PRIO_PROCESS, 0));
#endif
    }

    struct rusage struResUse;

    /* ----------------------------------------------------------------- */
    /* Get process usage data and keep calls together at the end of      */
    /* the function SysQueryProcess.                                     */
    iRc = getrusage(RUSAGE_SELF, &struResUse);
#if defined(ORX_WASM)
    if (iRc != 0)
    {
        context->InvalidRoutine();
        return NULLOBJECT;
    }
#endif
    if (iRc)
    {
        char buffer[100];
        snprintf(buffer, sizeof(buffer), "System error; errno = %d", HOST_ERRNO(errno));
        return context->NewStringFromAsciiz(buffer);
    }
    if (!strcasecmp(selector, "PTIME")) /* Calculate the used CPU time*/
    {
        uiUsedCPUmsec  = (unsigned int)struResUse.ru_utime.tv_usec / 1000;
        uiUsedCPUmsec += (unsigned int)struResUse.ru_stime.tv_usec / 1000;
        if (uiUsedCPUmsec >= 1000)
        {
            uiUsedCPUTime = uiUsedCPUmsec / 1000;
            uiUsedCPUmsec = uiUsedCPUmsec % 1000;
        }
        uiUsedCPUTime += (unsigned int)struResUse.ru_utime.tv_sec;
        uiUsedCPUTime += (unsigned int)struResUse.ru_stime.tv_sec;
        uiUsedHours   = uiUsedCPUTime / 3600;
        uiUsedMinutes = uiUsedCPUTime / 60;
        if (uiUsedMinutes >= 60)
        {
            uiUsedMinutes = uiUsedMinutes % 60;
        }
        if (uiUsedCPUTime >= 60)
        {
            uiUsedSeconds = uiUsedCPUTime % 60;
        }
        else
        {
            uiUsedSeconds = uiUsedCPUTime;
        }

        char buffer[200];
        snprintf(buffer, sizeof(buffer), "CPU_Time Summary: %2d:%.2d:%.2d:%.3d  Kernel:",
                 uiUsedHours, uiUsedMinutes, uiUsedSeconds, uiUsedCPUmsec);

        uiUsedCPUmsec = (unsigned int)struResUse.ru_stime.tv_usec / 1000;
        uiUsedCPUTime = (unsigned int)struResUse.ru_stime.tv_sec;
        uiUsedHours   = uiUsedCPUTime / 3600;
        uiUsedMinutes = uiUsedCPUTime / 60;
        if (uiUsedMinutes >= 60)
        {
            uiUsedMinutes = uiUsedMinutes % 60;
        }
        if (uiUsedCPUTime >= 60)
        {
            uiUsedSeconds = uiUsedCPUTime % 60;
        }
        else
        {
            uiUsedSeconds = uiUsedCPUTime;
        }

        size_t currLen = strlen(buffer);

        snprintf(buffer + currLen, sizeof(buffer) - currLen, " %2d:%.2d:%.2d:%.3d  User:", uiUsedHours,
                 uiUsedMinutes, uiUsedSeconds, uiUsedCPUmsec);

        currLen = strlen(buffer);

        uiUsedCPUmsec = (unsigned int)struResUse.ru_utime.tv_usec / 1000;
        uiUsedCPUTime = (unsigned int)struResUse.ru_utime.tv_sec;
        uiUsedHours   = uiUsedCPUTime / 3600;
        uiUsedMinutes = uiUsedCPUTime / 60;
        if (uiUsedMinutes >= 60)
        {
            uiUsedMinutes = uiUsedMinutes % 60;
        }
        if (uiUsedCPUTime >= 60)
        {
            uiUsedSeconds = uiUsedCPUTime % 60;
        }
        else
        {
            uiUsedSeconds = uiUsedCPUTime;
        }

        snprintf(buffer + currLen, sizeof(buffer) - currLen, " %2d:%.2d:%.2d:%.3d", uiUsedHours,
                 uiUsedMinutes, uiUsedSeconds, uiUsedCPUmsec);

        return context->NewStringFromAsciiz(buffer);
    }
    else if (!strcasecmp(selector, "PMEM"))  /* Show max memory RSS used   */
    {
        char buffer[100];
        snprintf(buffer, sizeof(buffer), "Max_Memory_RSS: %ld", struResUse.ru_maxrss);
        return context->NewStringFromAsciiz(buffer);
    }
    else if (!strcasecmp(selector, "PSWAPS")) /* Memory has been swapped   */
    {
        char buffer[100];
        snprintf(buffer, sizeof(buffer), "Memory_swaps: %ld", struResUse.ru_nswap);
        return context->NewStringFromAsciiz(buffer);
    }
    else if (!strcasecmp(selector, "PRCVDSIG")) /* Process received signals*/
    {
        char buffer[100];
        snprintf(buffer, sizeof(buffer), "Received_signals: %ld", struResUse.ru_nsignals);
        return context->NewStringFromAsciiz(buffer);
    }

    context->InvalidRoutine();
    return NULLOBJECT;
}

/*************************************************************************
* Function:  SysGetErrortext                                             *
*                                                                        *
* Syntax:    call SysGetErrortext errnumber                              *
*                                                                        *
* Params:    errnumber - error number to be described                    *
*                                                                        *
* Return:    Description or empty string                                 *
*************************************************************************/

RexxRoutine1(RexxStringObject, SysGetErrorText, int32_t, errnum)
{
#if defined(ORX_WASM)
    // a host whose error codes are its own: the functions return those
    if (hostRexxUtil() != NULL)
    {
        char text[1024];
        return hostRexxUtil()->errorText(errnum, text, sizeof(text)) ?
               context->NewStringFromAsciiz(text) : context->NullString();
    }
#endif
    const char *errmsg = strerror(HOST_ERRNO_REVERSE(errnum));
    if (errmsg == NULL)
    {
        return context->NullString();
    }
    else
    {
        return context->NewStringFromAsciiz(errmsg);
    }
}
