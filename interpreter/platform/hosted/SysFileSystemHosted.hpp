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
 * File names on the platforms that run inside a host.  The platform's code
 * (SysFileSystem) takes Unix names; a host whose file names are its own
 * (Windows: drives, backslashes, ;-separated lists) answers for them here.
 */

#ifndef SysFileSystemHosted_Included
#define SysFileSystemHosted_Included

#include <stddef.h>

class FileNameBuffer;

// A host's names have no ~: a name that starts with one is a name like
// any other (Windows: ~ is a file or a directory of the current directory).
class HostFileNames
{
 public:
    // is c a directory delimiter?
    virtual bool isDelimiter(char c) = 0;
    // the directory delimiter of the names the interpreter gives
    virtual const char *separator() = 0;
    // what separates the entries of a list of paths
    virtual const char *listSeparator() = 0;
    // the length of what a name has before its directories (a drive); 0 if
    // it has nothing
    virtual size_t rootLength(const char *name) = 0;
    // where FILESPEC's path starts: after the drive, if there is one
    virtual const char *pathStart(const char *name) = 0;
    // the last directory delimiter of a name, or NULL
    virtual const char *pathEnd(const char *name) = 0;
    // a name as the host gives it, made as the interpreter gives names
    virtual void fromHost(FileNameBuffer &name) = 0;
    // a name a program gives, made one the platform's code can take apart
    // (Unix delimiters)
    virtual void forPlatform(FileNameBuffer &name) = 0;
    // SysFileSystem::canonicalizeName()
    virtual bool canonicalize(FileNameBuffer &name) = 0;
    // a qualified name, with what exists of it as the file system stores it
    // (a qualified stream name, a name a search found)
    virtual void storedName(FileNameBuffer &name) = 0;
    // whether a name of a directory matches a pattern (SysFileIterator)
    virtual bool matches(const char *name, const char *pattern) = 0;
    // SysFileSystem::isHidden(), of a name that exists
    virtual bool isHidden(const char *name) = 0;
    // what a RexxUtil function that works on files returns for the error e
    // (errno) of an operation on name (fileSystemError(), RexxUtilCommon.cpp)
    virtual int systemError(int e, const char *name) = 0;
    // SysFileSystem::deleteDirectory()
    virtual int removeDirectory(const char *name) = 0;
    // SysFileSystem::isCaseSensitive()
    virtual bool isCaseSensitive(const char *name) = 0;
    // SysFileSystem::getRoots()
    virtual int roots(FileNameBuffer &roots) = 0;
    // SysFileSystem::getTemporaryPath(); false: as the platform does it
    virtual bool temporaryPath(FileNameBuffer &temporary) = 0;
};

// a host that has such names defines this (weak), and gives them or NULL
HostFileNames *orxWasmFileNames() __attribute__((weak));
// the host's file names, or NULL: Unix names
HostFileNames *hostFileNames();
// the file names of a Windows host, for the hosts that can run on one
// (SysFileSystemWindowsHost.cpp)
HostFileNames *windowsHostFileNames();

#endif
