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
 * File names on a Windows host, for the hosts that can run on one (Node, a
 * JVM): they give windowsHostFileNames() as their file names
 * (SysFileSystemHosted.hpp).  The file system is then the host's, whose
 * names are Windows names: the interpreter gives them as Windows does
 * (C:\dir\file, \\server\share\file), takes them with either slash, and
 * separates PATH lists with ';'.
 */

#include "RexxCore.h"
#include "SysFileSystemHosted.hpp"
#include "SysFileSystem.hpp"
#include "SystemInterpreter.hpp"
#include "FileNameBuffer.hpp"
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

class WindowsFileNames : public HostFileNames
{
 public:
    // '/' and also a backslash
    bool isDelimiter(char c) override { return c == '/' || c == '\\'; }
    const char *separator() override { return "\\"; }
    // PATH lists are ;-separated (C: has a colon)
    const char *listSeparator() override { return ";"; }
    size_t rootLength(const char *name) override;
    const char *pathStart(const char *name) override;
    const char *pathEnd(const char *name) override;
    void fromHost(FileNameBuffer &name) override;
    void forPlatform(FileNameBuffer &name) override;
    bool canonicalize(FileNameBuffer &name) override;
    int removeDirectory(const char *name) override;
    // NTFS names are case-insensitive (by default)
    bool isCaseSensitive(const char *name) override { return false; }
    int roots(FileNameBuffer &roots) override;
    bool temporaryPath(FileNameBuffer &temporary) override;
};


/**
 * A drive letter, "C:": a name that has one is not searched for (C:file is
 * relative to that drive's directory).
 */
size_t WindowsFileNames::rootLength(const char *name)
{
    return (isalpha((unsigned char)name[0]) && name[1] == ':') ? 2 : 0;
}


/**
 * After the first colon, as on Windows: FILESPEC's drive is everything up to
 * it (C:, \\?\C:, NUL:).
 */
const char *WindowsFileNames::pathStart(const char *name)
{
    const char *colon = strchr(name, ':');
    return colon == NULL ? name : colon + 1;
}


/**
 * The last '/' or backslash.
 */
const char *WindowsFileNames::pathEnd(const char *name)
{
    const char *slash = strrchr(name, '/');
    const char *backslash = strrchr(name, '\\');
    return (backslash != NULL && (slash == NULL || backslash > slash)) ? backslash : slash;
}


// write every directory delimiter of a name as one of the two
static void setDelimiters(FileNameBuffer &name, char slash)
{
    for (size_t i = 0; name.at(i) != '\0'; i++)
    {
        if (name.at(i) == '/' || name.at(i) == '\\')
        {
            name.at(i) = slash;
        }
    }
}


/**
 * C:/dir -> C:\dir
 */
void WindowsFileNames::fromHost(FileNameBuffer &name)
{
    setDelimiters(name, '\\');
}


/**
 * C:\dir -> C:/dir (~ is not the home directory, as on Windows).
 */
void WindowsFileNames::forPlatform(FileNameBuffer &name)
{
    setDelimiters(name, '/');
}


/**
 * The length of the root part of a name with forward slashes,
 * "C:" or "//server/share"; 0 if it has none.
 */
static size_t windowsRootLength(const char *name)
{
    if (isalpha((unsigned char)name[0]) && name[1] == ':')
    {
        return 2;
    }
    if (name[0] == '/' && name[1] == '/' && name[2] != '/' && name[2] != '\0')
    {
        const char *server = strchr(name + 2, '/');
        if (server == NULL)
        {
            return strlen(name);
        }
        const char *share = strchr(server + 1, '/');
        return share == NULL ? strlen(name) : (size_t)(share - name);
    }
    return 0;
}


/**
 * What Windows does to the names of a path when it normalizes it
 * (GetFullPathName(), and every function that opens a file), and Node does
 * not (it gives Windows every name with \\?\, which skips this): a name
 * that ends in one period loses it ("d.\x" is d\x, but "d..\x" stays), and
 * the last name loses every period and space at its end ("a. ." is a,
 * "x\..." is x\).  The path is what follows the root, with forward
 * slashes.  common/platform/node/node-pre.js does the same to the names
 * that go to Node.
 */
static void trimNames(FileNameBuffer &path)
{
    size_t to = 0;
    size_t from = 0;
    for (;;)
    {
        size_t start = from;
        while (path.at(from) != '\0' && path.at(from) != '/')
        {
            from++;
        }
        size_t end = from;
        size_t length = end - start;
        bool relative = (length == 1 && path.at(start) == '.') ||
                        (length == 2 && path.at(start) == '.' && path.at(start + 1) == '.');
        if (!relative && path.at(from) == '\0')
        {
            while (end > start && (path.at(end - 1) == '.' || path.at(end - 1) == ' '))
            {
                end--;
            }
        }
        else if (!relative && length >= 2 && path.at(end - 1) == '.' && path.at(end - 2) != '.')
        {
            end--;
        }
        for (size_t i = start; i < end; i++)
        {
            path.at(to++) = path.at(i);
        }
        if (path.at(from) == '\0')
        {
            break;
        }
        path.at(to++) = path.at(from++);
    }
    path.at(to) = '\0';
}


/**
 * A device of Windows (NUL, CON, AUX, PRN, COM1 to COM9, LPT1 to LPT9,
 * CONIN$, CONOUT$) as the last name of a path on a drive, in any case and
 * with a colon, periods or spaces at its end ("dir\nul:"), is the device,
 * as Windows takes it: the name becomes the device's, as written ("nul").
 * Not with an extension (nul.txt is a file), on a server (\\server\share\NUL)
 * or in a name that starts with \\?\ or \\.\.  common/platform/node/
 * node-pre.js gives Node such a name as \\.\NUL.
 *
 * @param name   A qualified name on a drive, with backslashes.
 */
static void deviceName(FileNameBuffer &name)
{
    const char *text = name;
    const char *last = strrchr(text, '\\');
    last = last == NULL ? text : last + 1;
    size_t length = strlen(last);
    if (length > 0 && last[length - 1] == ':')
    {
        length--;
    }
    while (length > 0 && (last[length - 1] == '.' || last[length - 1] == ' '))
    {
        length--;
    }
    static const char *devices[] = {"NUL", "CON", "AUX", "PRN", "CONIN$", "CONOUT$", NULL};
    bool device = false;
    for (const char **d = devices; *d != NULL && !device; d++)
    {
        device = length == strlen(*d) && strncasecmp(last, *d, length) == 0;
    }
    if (!device && length == 4 && (strncasecmp(last, "COM", 3) == 0 || strncasecmp(last, "LPT", 3) == 0))
    {
        device = last[3] >= '1' && last[3] <= '9';
    }
    if (device)
    {
        FileNameBuffer only;
        only.set(last, length);
        name = only;
    }
}


/**
 * canonicalizeName(): the name gets the current directory, or the current
 * drive (\dir), and . and .. are removed after the root part (C: with its
 * letter in upper case, or \\server\share): C:\dir\file.  The work is done
 * with forward slashes, as the platform's normalizePathName() wants them.
 * A period or a space at the end of a name goes as Windows takes it
 * (trimNames()), but in a name that starts with \\?\.  A device's name is the
 * device (deviceName()).  A name that starts with ~ is relative, as on Windows.
 *
 * @param name   The current working name.
 *
 * @return true if this was valid enough to normalize.
 */
bool WindowsFileNames::canonicalize(FileNameBuffer &name)
{
    // \\?\ asks Windows to take the name as it is (with backslashes only)
    bool asItIs = name.startsWith("\\\\?\\");
    setDelimiters(name, '/');

    FileNameBuffer full;
    size_t root = windowsRootLength(name);
    if (root == 0 || (root == 2 && name.at(2) != '/'))
    {
        FileNameBuffer current;
        if (!SysFileSystem::getCurrentDirectory(current))
        {
            return false;
        }
        setDelimiters(current, '/');
        size_t currentRoot = windowsRootLength(current);
        if (root == 0 && name.startsWith('/'))
        {
            // \\dir: the root of the current drive
            full.set(current, currentRoot);
            full += name;
        }
        else if (root == 0)
        {
            full = current;
            full += '/';
            full += name;
        }
        // C:file: relative to the current directory if that is on drive C:,
        // otherwise to C:'s root (Node keeps no directory per drive)
        else if (currentRoot == 2 && toupper((unsigned char)current.at(0)) == toupper((unsigned char)name.at(0)))
        {
            full = current;
            // C: alone is the current directory itself
            if (name.at(2) != '\0')
            {
                full += '/';
                full += ((const char *)name) + 2;
            }
        }
        else
        {
            full.set(name, 2);
            full += '/';
            full += ((const char *)name) + 2;
        }
    }
    else
    {
        full = name;
    }

    // one delimiter between names, but for the two of a UNC name's start
    // (a directory that ends with one and gets another: the platform's
    // normalizePathName() does not take "a//.." as it takes "a/.."; and
    // \\server\\share is \\server\share, as Windows takes it)
    size_t start = (full.at(0) == '/' && full.at(1) == '/') ? 2 : 0;
    size_t to = start;
    for (size_t from = start; full.at(from) != '\0'; from++)
    {
        if (full.at(from) != '/' || to == start || full.at(to - 1) != '/')
        {
            full.at(to++) = full.at(from);
        }
    }
    full.at(to) = '\0';
    root = windowsRootLength(full);
    FileNameBuffer rest;
    if (full.at(root) == '\0')
    {
        // a drive's root is C:\; a UNC root (\\server, \\server\share,
        // \\?\) stays as it is, as Windows gives it
        rest = root == 2 ? "/" : "";
    }
    else if (!SysFileSystem::normalizePathName(((const char *)full) + root, rest))
    {
        return false;
    }
    else if (!asItIs)
    {
        trimNames(rest);
    }
    name.set(full, root);
    if (root == 2)
    {
        name.at(0) = (char)toupper((unsigned char)name.at(0));
    }
    name += rest;
    setDelimiters(name, '\\');
    if (!asItIs && root == 2)
    {
        deviceName(name);
    }
    return true;
}


/**
 * remove() tries unlink() first, which fails here with EPERM (not EISDIR)
 * for a directory, and stops.
 */
int WindowsFileNames::removeDirectory(const char *name)
{
    return rmdir(name) == 0 ? 0 : errno;
}


/**
 * The drives, "C:\" and so on, each ending with a null.
 */
int WindowsFileNames::roots(FileNameBuffer &roots)
{
    char list[26 * 4];
    size_t length = 0;
    int count = 0;
    for (char drive = 'A'; drive <= 'Z'; drive++)
    {
        char root[4] = { drive, ':', '\\', '\0' };
        if (SysFileSystem::isDirectory(root))
        {
            memcpy(list + length, root, 4);
            length += 4;
            count++;
        }
    }
    roots.set(list, length);
    return count;
}


/**
 * TMP, TEMP, USERPROFILE or the current directory, as it is, as native ooRexx
 * on Windows does (SysFileSystem::getTemporaryPath() of platform/windows).
 */
bool WindowsFileNames::temporaryPath(FileNameBuffer &temporary)
{
    if (!SystemInterpreter::getEnvironmentVariable("TMP", temporary) &&
        !SystemInterpreter::getEnvironmentVariable("TEMP", temporary) &&
        !SystemInterpreter::getEnvironmentVariable("USERPROFILE", temporary) &&
        !SysFileSystem::getCurrentDirectory(temporary))
    {
        return false;
    }
    return true;
}


/**
 * The file names of a Windows host.
 */
HostFileNames *windowsHostFileNames()
{
    static WindowsFileNames windowsFileNames;
    return &windowsFileNames;
}
