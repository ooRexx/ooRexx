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
#include "SysProcess.hpp"
#include "SysFile.hpp"
#include "SysWasmHost.hpp"
#include <sys/stat.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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
    void storedName(FileNameBuffer &name) override;
    bool matches(const char *name, const char *pattern) override;
    int isHidden(const char *name) override;
    int attributes(const char *name) override;
    int setAttributes(const char *name, int attributes) override;
    void forgetAttributes() override;
    int systemError(int e, const char *name) override;
    int removeDirectory(const char *name) override;
    int checkDelete(const char *name) override;
    int checkMove(const char *from, const char *to) override;
    int checkCopy(const char *from, const char *to) override;
    int canRead(const char *name) override;
    int canWrite(const char *name) override;
    bool linksAreEntries() override { return true; }
    bool isCaseSensitive(const char *name) override;
    int roots(FileNameBuffer &roots) override;
    bool temporaryPath(FileNameBuffer &temporary) override;
};


/**
 * Whether a name's directory tells names apart by case, as the host says
 * (orxWasmCaseSensitive()); a directory is not, by default, on NTFS, which
 * is the answer when the host cannot tell.
 */
bool WindowsFileNames::isCaseSensitive(const char *name)
{
    return orxWasmCaseSensitive != NULL && orxWasmCaseSensitive(name) == 1;
}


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


// removeDirectory() of something that is not a directory, which has an error
// code of its own on Windows: more than any errno
#define NOT_A_DIRECTORY 100267

/**
 * remove() tries unlink() first, which fails here with EPERM (not EISDIR)
 * for a directory, and stops.  RemoveDirectory() removes a symbolic link to a
 * directory (the link only), which rmdir() does not.
 */
int WindowsFileNames::removeDirectory(const char *name)
{
    if (rmdir(name) == 0)
    {
        return 0;
    }
    int error = errno;
    if (SysFileSystem::isDirectory(name))
    {
        return SysFileSystem::isLink(name) && unlink(name) == 0 ? 0 : error;
    }
    return SysFileSystem::exists(name) ? NOT_A_DIRECTORY : error;
}


/**
 * Whether the host opens a file, with a sharing mode: 1 it does, 0 it does
 * not, -1 if it has no sharing modes for this name (orxWasmOpen()).
 */
static int opens(const char *name, int flags, int share)
{
    int fd = orxWasmOpen != NULL ? orxWasmOpen(name, flags, 0, share) : -2;
    if (fd >= 0)
    {
        close(fd);
    }
    return fd >= 0 ? 1 : fd == -2 ? -1 : 0;
}


/**
 * Windows is asked by opening the file, as native ooRexx on Windows does: so
 * a link is what it names, and permissions and who has the file open count.
 * access() has the read-only attribute only, and that of a link itself.  A
 * directory is read by listing it.
 */
int WindowsFileNames::canRead(const char *name)
{
    if (SysFileSystem::isDirectory(name))
    {
        DIR *directory = opendir(name);
        if (directory == NULL)
        {
            return 0;
        }
        closedir(directory);
        return 1;
    }
    return opens(name, O_RDONLY, RX_SH_DENYWR);
}


/**
 * The same for writing, but a directory, whose read-only attribute is the
 * answer, natively too: the platform's.  Native ooRexx shares the file for
 * writing only, which fails if anybody has it open to read it, as every
 * stream does; a host may have no such mode, so here it is not shared.
 */
int WindowsFileNames::canWrite(const char *name)
{
    return SysFileSystem::isDirectory(name) ? -1 : opens(name, O_WRONLY, RX_SH_DENYRW);
}


/**
 * Windows does not delete a directory as a file, nor a link to one (a
 * junction, a symbolic link), which unlink() would delete.  Any other link is
 * deleted whatever it names.  A file is not deleted if it is read-only (only
 * the attribute counts: a file that cannot be written for lack of permission
 * can be deleted), nor while it is open, which a host may do (libuv opens
 * files so that they can be deleted): it is open if it opens shared only.
 */
int WindowsFileNames::checkDelete(const char *name)
{
    if (SysFileSystem::isDirectory(name))
    {
        return EPERM;
    }
    if (SysFileSystem::isLink(name))
    {
        return unlink(name) == 0 ? 0 : errno;
    }
    if (access(name, W_OK) != 0)
    {
        return errno;
    }
    if (opens(name, O_RDONLY, RX_SH_DENYRW) == 0 && opens(name, O_RDONLY, RX_SH_DENYNO) == 1)
    {
        return EBUSY;
    }
    return unlink(name) == 0 ? 0 : errno;
}


// whether two names are the same file
static bool sameFile(const char *name1, const char *name2)
{
    if (orxWasmSameFile != NULL)
    {
        int same = orxWasmSameFile(name1, name2);
        if (same >= 0)
        {
            return same == 1;
        }
    }
    return strcasecmp(name1, name2) == 0;
}


/**
 * MoveFile(): a file that does not exist is that error, also when the target
 * exists; a file to itself is done (a name in another case stays as it is
 * stored: the names are qualified as they are stored); and a target that
 * exists, a directory too, is not replaced.
 */
int WindowsFileNames::checkMove(const char *from, const char *to)
{
    if (!SysFileSystem::exists(from))
    {
        return ENOENT;
    }
    if (strcmp(from, to) == 0)
    {
        return 0;
    }
    return SysFileSystem::exists(to) ? EEXIST : -1;
}


/**
 * CopyFile(): a directory is not copied, nor replaced, and a file that is
 * copied to itself is in use.
 */
int WindowsFileNames::checkCopy(const char *from, const char *to)
{
    if (!SysFileSystem::exists(from))
    {
        return ENOENT;
    }
    if (SysFileSystem::isDirectory(from) || SysFileSystem::isDirectory(to))
    {
        return EISDIR;
    }
    return SysFileSystem::exists(to) && sameFile(from, to) ? EBUSY : -1;
}


/**
 * The name of an entry of a directory as the directory lists it: the one
 * whose name is name as it is written, or else the one whose name is name
 * in another case, if name as it is written exists (NTFS is
 * case-insensitive; a directory made case-sensitive, fsutil file
 * setCaseSensitiveInfo, is not: there A.TXT is not a.txt, as natively,
 * where GetLongPathName() fails for it); or, when none is, the host's (an
 * 8.3 name, orxWasmStoredName()).
 *
 * @param directory The directory, with backslashes (a root ends with one).
 * @param name      The entry's name, as it is written.
 * @param length    The length of name.
 * @param stored    The name as stored, when this returns true.
 *
 * @return true if the entry exists and its name is in stored.
 */
static bool storedEntry(const char *directory, const char *name, size_t length, FileNameBuffer &stored)
{
    // the name in the directory, as it is written
    FileNameBuffer full;
    full = directory;
    if (*directory != '\0' && !full.endsWith('\\'))
    {
        full += '\\';
    }
    FileNameBuffer last;
    last.set(name, length);
    full += last;

    // the platform's code opens a directory by a name with forward slashes
    FileNameBuffer open;
    open = *directory == '\0' ? "." : directory;
    setDelimiters(open, '/');
    DIR *handle = opendir(open);
    if (handle != NULL)
    {
        struct dirent *entry;
        bool exact = false;
        bool caseless = false;
        FileNameBuffer other;
        while (!exact && (entry = readdir(handle)) != NULL)
        {
            if (strlen(entry->d_name) == length)
            {
                if (strncmp(entry->d_name, name, length) == 0)
                {
                    exact = true;
                }
                else if (!caseless && strncasecmp(entry->d_name, name, length) == 0)
                {
                    caseless = true;
                    other = entry->d_name;
                }
            }
        }
        closedir(handle);
        if (exact)
        {
            stored = last;
            return true;
        }
        if (caseless && SysFileSystem::exists(full))
        {
            stored = other;
            return true;
        }
    }

    // not listed as written: a name that exists all the same is one the file
    // system stores under another name, which the host may know
    char buffer[256];
    if (orxWasmStoredName != NULL && SysFileSystem::exists(full) &&
        orxWasmStoredName(full, buffer, sizeof(buffer)) == 1)
    {
        stored = buffer;
        return true;
    }
    return false;
}


/**
 * What exists of a qualified name, as the file system stores it, and the rest
 * as it is: the case its directories and file were made with, and long names
 * for 8.3 names (native ooRexx on Windows: getLongName() and
 * getProperPathCase() of platform/windows, GetLongPathName() and
 * FindFirstFile()).  The root (C:, \\server\share) and a name that starts
 * with \\?\ or \\.\ stay as they are.
 *
 * @param name   A qualified name, with backslashes.
 */
void WindowsFileNames::storedName(FileNameBuffer &name)
{
    if (name.startsWith("\\\\?\\") || name.startsWith("\\\\.\\"))
    {
        return;
    }
    setDelimiters(name, '/');
    size_t root = windowsRootLength(name);
    setDelimiters(name, '\\');
    if (root == 0)
    {
        return;
    }

    // the directory so far, as stored: the root and its delimiter
    FileNameBuffer stored;
    size_t start = root;
    if (name.at(start) == '\\')
    {
        start++;
    }
    stored.set(name, start);
    const char *rest = ((const char *)name) + start;
    while (*rest != '\0')
    {
        const char *end = strchr(rest, '\\');
        size_t length = end == NULL ? strlen(rest) : (size_t)(end - rest);
        FileNameBuffer entry;
        if (length == 0 || !storedEntry(stored, rest, length, entry))
        {
            // what does not exist stays as it is written
            break;
        }
        stored += entry;
        rest += length;
        if (*rest == '\\')
        {
            stored += '\\';
            rest++;
        }
    }
    stored += rest;
    name = stored;
}


/**
 * The length of the character that starts at text, in UTF-8.
 */
static size_t characterLength(const char *text)
{
    size_t length = 1;
    while ((text[length] & 0xC0) == 0x80)
    {
        length++;
    }
    return length;
}


/**
 * Whether a name matches a pattern (windowsHostFileNames()->matches()), the
 * first *.* already made *.
 */
static bool windowsMatch(const char *name, const char *pattern)
{
    for (;;)
    {
        if (*pattern == '*')
        {
            while (*pattern == '*')
            {
                pattern++;
            }
            for (;;)
            {
                if (windowsMatch(name, pattern))
                {
                    return true;
                }
                if (*name == '\0')
                {
                    return false;
                }
                name += characterLength(name);
            }
        }
        if (*name == '\0')
        {
            // a ? that ends the pattern may match nothing
            return *pattern == '\0' || (pattern[0] == '?' && pattern[1] == '\0');
        }
        if (*pattern == '\0')
        {
            return false;
        }
        if (*pattern == '?')
        {
            name += characterLength(name);
        }
        else if (toupper((unsigned char)*name) == toupper((unsigned char)*pattern))
        {
            name++;
        }
        else
        {
            return false;
        }
        pattern++;
    }
}


/**
 * Whether a name of a directory matches a pattern of SysFileTree, as native
 * ooRexx on Windows matches it (FindFirstFile() and then PathMatchSpecEx(),
 * SysFileIterator of platform/windows; measured, tests/windows/wildcards.rex
 * of the WebAssembly port): in any case; * any characters, ? one; the first
 * "*.*" of the pattern is "*" ("*.*" matches every name, "*.*.*" every name
 * with a period); a ? that ends the pattern may also match nothing at the
 * end of the name ("noext?" matches noext, "noext??" does not); [ and ] are
 * characters like any other.
 */
bool WindowsFileNames::matches(const char *name, const char *pattern)
{
    const char *star = strstr(pattern, "*.*");
    if (star == NULL)
    {
        return windowsMatch(name, pattern);
    }
    FileNameBuffer first;
    first.set(pattern, star - pattern + 1);
    first += star + 3;
    return windowsMatch(name, first);
}


/**
 * Only the hidden attribute makes a file hidden on Windows (a name that
 * starts with a period does not), and the host may tell it
 * (orxWasmFileHidden()); without it, or when it cannot, it is not known.
 */
int WindowsFileNames::isHidden(const char *name)
{
    return orxWasmFileHidden != NULL ? orxWasmFileHidden(name) : -1;
}


/**
 * SysFileTree's attributes (archive, hidden, read-only, system) are the
 * host's (orxWasmFileAttributes()); without it they are not known.
 */
int WindowsFileNames::attributes(const char *name)
{
    return orxWasmFileAttributes != NULL ? orxWasmFileAttributes(name) : -1;
}


/**
 * And the host sets them (orxWasmSetFileAttributes()), or cannot.
 */
int WindowsFileNames::setAttributes(const char *name, int attributes)
{
    return orxWasmSetFileAttributes != NULL ? orxWasmSetFileAttributes(name, attributes) : -1;
}


/**
 * What the host remembers of a directory's attributes is forgotten.
 */
void WindowsFileNames::forgetAttributes()
{
    if (orxWasmFileAttributes != NULL)
    {
        orxWasmFileAttributes(NULL);
    }
}


/**
 * The error a RexxUtil function that works on files returns on Windows: the
 * error code of Windows for what errno says (native ooRexx on Windows returns
 * GetLastError()).  A name that does not exist is ERROR_FILE_NOT_FOUND (2),
 * or ERROR_PATH_NOT_FOUND (3) when its directory does not exist either; the
 * platform's code may say EACCES for it.
 * A name with a character that no name has is ERROR_INVALID_NAME (123).
 * An errno with no code of its own here is given as HOST_ERRNO() gives it.
 *
 * @param e      The errno of the operation (not 0).
 * @param name   The name it worked on (the source of a copy or a move).
 */
int WindowsFileNames::systemError(int e, const char *name)
{
    // (\\?\ starts a name that goes as it is)
    if (strpbrk(strncmp(name, "\\\\?\\", 4) == 0 ? name + 4 : name, "<>\"|?*") != NULL)
    {
        return 123;             // ERROR_INVALID_NAME
    }
    if ((e == ENOENT || e == EACCES || e == ENOTDIR) && !SysFileSystem::exists(name))
    {
        FileNameBuffer directory;
        directory = name;
        const char *end = pathEnd(directory);
        if (end != NULL)
        {
            // C:\file: the root, with its delimiter
            size_t length = end - (const char *)directory;
            directory.truncate(length == 2 && directory.at(1) == ':' ? length + 1 : length);
        }
        return end == NULL || SysFileSystem::isDirectory(directory) ? 2 : 3;
    }
    switch (e)
    {
        case ENOENT:            // the target's directory (copy, move), or
        {                       // the source is a broken link (access() does
            struct stat target; // not follow it under Node)
            return SysFileSystem::isLink(name) && stat(name, &target) != 0 ? 2 : 3;
        }
        case ENOTDIR:
            return 3;           // ERROR_PATH_NOT_FOUND
        case EACCES:
        case EPERM:             // unlink() of a directory
        case EISDIR:            // a copy to a directory
            return 5;           // ERROR_ACCESS_DENIED
        case EBUSY:
            return 32;          // ERROR_SHARING_VIOLATION
        case ENOSPC:
            return 112;         // ERROR_DISK_FULL
        case ENOTEMPTY:
            return 145;         // ERROR_DIR_NOT_EMPTY
        case EEXIST:
            return 183;         // ERROR_ALREADY_EXISTS
        case ENAMETOOLONG:
            return 206;         // ERROR_FILENAME_EXCED_RANGE
        case NOT_A_DIRECTORY:
            return 267;         // ERROR_DIRECTORY
        default:
            return SysProcess::hostErrno(e);
    }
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
