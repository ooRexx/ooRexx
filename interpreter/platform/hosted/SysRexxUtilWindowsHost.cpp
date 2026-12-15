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
 * RexxUtil on a Windows host, for the hosts that can run on one (Node, a
 * JVM): they give windowsHostRexxUtil() (SysRexxUtilHosted.hpp).  What the
 * functions answer is what native ooRexx on Windows answers, as far as the
 * host can tell it.
 */

#include "SysRexxUtilHosted.hpp"
#include "SysWasmHost.hpp"
#include <errno.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/resource.h>
#include <unistd.h>

// error codes of Windows
#define WINDOWS_ACCESS_DENIED   5
#define WINDOWS_INVALID_HANDLE  6
#define WINDOWS_NOT_SUPPORTED  50

class WindowsRexxUtil : public HostRexxUtil
{
 public:
    bool errorText(int code, char *buffer, size_t size) override;
    const char *priorityName(int nice) override;
    int setPriority(RexxCallContext *context, RexxObjectPtr priorityClass, RexxObjectPtr level) override;
    int clearScreen() override;
    bool validTime(const struct tm *time) override;
    // also the creation time (orxWasmFileCreationTime())
    const char *timeSelectors() override { return orxWasmFileCreationTime != NULL ? "CAW" : "AW"; }
};


/**
 * The text Windows has for an error code (FormatMessage()), which only the
 * host can get.  The RexxUtil functions return Windows' codes here
 * (HostFileNames::systemError()): the C library's texts, for errno, would be
 * about other errors.
 */
bool WindowsRexxUtil::errorText(int code, char *buffer, size_t size)
{
    return orxWasmErrorText != NULL && orxWasmErrorText(code, buffer, (int)size) == 1;
}


// the priority classes of SysSetPriority() and SysQueryProcess(), by the
// number SysSetPriority() takes, and the nice value that the hosts (libuv)
// give each
static const struct { const char *name; int nice; } priorities[] =
{
    { "IDLE", 19 }, { "NORMAL", 0 }, { "HIGH", -14 }, { "REALTIME", -20 }
};


/**
 * As natively, a class that SysSetPriority() cannot set is UNKNOWN.
 */
const char *WindowsRexxUtil::priorityName(int nice)
{
    for (size_t i = 0; i < sizeof(priorities) / sizeof(priorities[0]); i++)
    {
        if (priorities[i].nice == nice)
        {
            return priorities[i].name;
        }
    }
    return "UNKNOWN";
}


/**
 * SysSetPriority(class, level): the class is 0 to 3 or its name, the level
 * -15 to 15 or a name.  The level is the thread's, which no host can set:
 * any but 0 (NORMAL) is ERROR_NOT_SUPPORTED, and then nothing is set.
 */
int WindowsRexxUtil::setPriority(RexxCallContext *context, RexxObjectPtr priorityClass, RexxObjectPtr level)
{
    static const char *levels[] = { "ABOVE_NORMAL", "BELOW_NORMAL", "HIGHEST", "LOWEST", "IDLE", "TIME_CRITICAL" };

    // both are required
    if (priorityClass == NULLOBJECT || level == NULLOBJECT)
    {
        context->InvalidRoutine();
        return 0;
    }

    wholenumber_t number = -1;
    if (!context->WholeNumber(priorityClass, &number))
    {
        const char *name = context->ObjectToStringValue(priorityClass);
        for (int i = 0; i < 4; i++)
        {
            if (strcasecmp(name, priorities[i].name) == 0)
            {
                number = i;
            }
        }
    }
    if (number < 0 || number > 3)
    {
        context->InvalidRoutine();
        return 0;
    }

    wholenumber_t threadLevel = 0;
    if (context->WholeNumber(level, &threadLevel))
    {
        if (threadLevel < -15 || threadLevel > 15)
        {
            context->InvalidRoutine();
            return 0;
        }
    }
    else
    {
        const char *name = context->ObjectToStringValue(level);
        bool known = strcasecmp(name, "NORMAL") == 0;
        for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); i++)
        {
            if (strcasecmp(name, levels[i]) == 0)
            {
                known = true;
                threadLevel = 1;
            }
        }
        if (!known)
        {
            context->InvalidRoutine();
            return 0;
        }
    }
    if (threadLevel != 0)
    {
        return WINDOWS_NOT_SUPPORTED;
    }
    return setpriority(PRIO_PROCESS, 0, priorities[number].nice) == 0 ? 0 : WINDOWS_ACCESS_DENIED;
}


/**
 * As natively, an output that is not a console cannot be cleared
 * (ERROR_INVALID_HANDLE); a console, with the command of Windows.
 */
int WindowsRexxUtil::clearScreen()
{
    if (!isatty(STDOUT_FILENO))
    {
        return WINDOWS_INVALID_HANDLE;
    }
    if (orxWasmCommandRun == NULL)
    {
        return WINDOWS_NOT_SUPPORTED;
    }
    char shell[] = "cmd.exe";
    char option[] = "/c";
    char command[] = "cls";
    char *argv[] = { shell, option, command, NULL };
    return orxWasmCommandRun(argv, environ, NULL, NULL, 0, 0) == 0 ? 0 : WINDOWS_NOT_SUPPORTED;
}


/**
 * Windows does not take a date or a time that does not exist (the 13th
 * month), where mktime() would make another one of it; natively, nor a year
 * before 1800.
 */
bool WindowsRexxUtil::validTime(const struct tm *time)
{
    static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int year = time->tm_year + 1900;
    if (year < 1800 || time->tm_mon < 0 || time->tm_mon > 11)
    {
        return false;
    }
    int last = days[time->tm_mon];
    if (time->tm_mon == 1 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)))
    {
        last = 29;
    }
    return time->tm_mday >= 1 && time->tm_mday <= last && time->tm_hour >= 0 && time->tm_hour <= 23 &&
           time->tm_min >= 0 && time->tm_min <= 59 && time->tm_sec >= 0 && time->tm_sec <= 59;
}


/**
 * RexxUtil on a Windows host.
 */
HostRexxUtil *windowsHostRexxUtil()
{
    static WindowsRexxUtil windowsRexxUtil;
    return &windowsRexxUtil;
}
