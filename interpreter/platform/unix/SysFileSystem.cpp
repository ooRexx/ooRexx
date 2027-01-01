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
/* REXX Kernel                                                                */
/*                                                                            */
/* Unix implementation of the SysFileSystem class.                            */
/*                                                                            */
/******************************************************************************/

#include "RexxCore.h"

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <utime.h>
#include <pwd.h>
#include <errno.h>
#include <fnmatch.h>
#ifdef HAVE_FS_CASEFOLD_FL
# include <linux/fs.h>
# include <sys/ioctl.h>
#endif
#if defined(__APPLE__)
# include <limits.h>
# include <sys/attr.h>
#endif
#include "SysFileSystem.hpp"
#include "Utilities.hpp"
#include "ActivityManager.hpp"
#include "FileNameBuffer.hpp"
#include "SysProcess.hpp"
#if defined(ORX_WASM)
#include "SysFileSystemHosted.hpp"    // a host whose file names are its own (platform/hosted)
#include "SysWasmHost.hpp"            // the host's end of line
#endif

/**
 * Is this a directory delimiter?
 */
static inline bool isPathDelimiter(char c)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->isDelimiter(c);
    }
#endif
    return c == '/';
}

#if defined(__APPLE__)
/**
 * Replace each part of a qualified name with the name it has on the disk
 * (bug #2374). The disks of macOS normally ignore case, so that a file can be
 * found by a name that is not its own, and a package asked for by two such
 * names would be loaded twice.
 *
 * Symbolic links keep their own names: they are not resolved, as fcntl() with
 * F_GETPATH and realpath() would do. From the first part that does not exist,
 * or that the file system cannot name, the rest stays as it is.
 *
 * @param name   The qualified name, updated in place.
 */
static void nameOnDisk(FileNameBuffer &name)
{
    struct attrlist request;
    memset(&request, 0, sizeof(request));
    request.bitmapcount = ATTR_BIT_MAP_COUNT;
    request.commonattr = ATTR_CMN_NAME;

    // the name follows the reference to it; a character is at most 3 bytes
    struct
    {
        uint32_t        length;
        attrreference_t name;
        char            space[NAME_MAX * 3 + 1];
    } reply;

    FileNameBuffer stored;               // the parts already done
    char *path = name;                   // always starts with a slash
    char *part = path;

    // the root itself is never asked for: its name is the name of the volume.
    // A trailing slash stops the loop, and is copied with the rest
    while (part[0] == '/' && part[1] != '\0')
    {
        char *end = part + 1 + strcspn(part + 1, "/");
        char next = *end;
        *end = '\0';                     // ask for the path up to this part

        size_t done = stored.length();
        bool found = getattrlist(path, &request, &reply, sizeof(reply), FSOPT_NOFOLLOW) == 0;
        if (found)
        {
            const char *diskName = (const char *)&reply.name + reply.name.attr_dataoffset;
            stored += '/';
            stored += diskName;
            // a different name is only taken if it leads to the same file
            if (strcmp(diskName, part + 1) != 0)
            {
                struct stat64 asked, given;
                found = lstat64(path, &asked) == 0 && lstat64(stored, &given) == 0 &&
                        asked.st_dev == given.st_dev && asked.st_ino == given.st_ino;
            }
        }
        *end = next;
        if (!found)
        {
            stored.truncate(done);
            break;
        }
        part = end;
    }
    stored += part;
    name = stored;
}
#endif


/**
 * A qualified name found or made, with what exists of it as it is stored:
 * by macOS, or by a host whose file names are its own (Windows: the case it
 * was made with).
 */
static inline void storedName(FileNameBuffer &name)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        hostFileNames()->storedName(name);
    }
#elif defined(__APPLE__)
    nameOnDisk(name);
#endif
}

/**
 * Whether a name of a directory matches a pattern: fnmatch(), or as a host
 * whose file names are its own matches it.
 */
static inline bool matchesPattern(const char *pattern, const char *name, int flags)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->matches(name, pattern);
    }
#endif
    return fnmatch(pattern, name, flags) == 0;
}

const char SysFileSystem::EOF_Marker = 0x1A;
const char *SysFileSystem::EOL_Marker = "\n";
#if !defined(ORX_WASM)
const char SysFileSystem::PathDelimiter = '/';
#endif
const char SysFileSystem::NewLine = '\n';
const char SysFileSystem::CarriageReturn = '\r';

// .DateTime~new(1970, 1, 1) - .DateTime~new(1, 1, 1)~totalSeconds
const int64_t StatEpoch = 62135596800;           // seconds between 0001-01-01 and 1970-01-01
const int64_t NoTimeStamp = -999999999999999999; // invalid file time


/**
 * Get the fully qualified name for a file.
 *
 * @param name     The input file name.
 * @param fullName The return full file name
 */
void SysFileSystem::qualifyStreamName(const char *name, FileNameBuffer &fullName)
{
    // if already expanded, then do nothing
    if (fullName.length() != 0)
    {
        return;                           /* nothing more to do               */
    }

    // copy this over and canonicalize the name
    fullName = name;
    if (!SysFileSystem::canonicalizeName(fullName))
    {
        // reset to a null string for any failures
        fullName = "";
    }
    else
    {
        storedName(fullName);
    }
    return;
}


/**
 * Test if a given file exists.
 *
 * @param fname  The target file name.
 *
 * @return true if the file exists, false otherwise.
 */
bool SysFileSystem::fileExists(const char *fname)
{
    struct stat64 filestat;              // file attributes
    int rc;                              // stat function return code

    rc = stat64(fname, &filestat);
    if (rc == 0)
    {
        if (S_ISREG(filestat.st_mode))
        {
            return true;
        }
    }
    return false;
}


/**
 * Extract directory information from a file name.
 *
 * @param file   The input file name.  If this represents a real source file,
 *               this will be fully resolved.
 *
 * @return The directory portion of the file name.  If the file name
 *         does not include a directory portion, then OREF_NULL is returned.
 */
RexxString* SysFileSystem::extractDirectory(RexxString *file)
{
    const char *pathName = file->getStringData();
    const char *endPtr = pathName + file->getLength() - 1;

    // scan backwards looking for a directory delimiter.  This name should
    // be fully qualified, so we don't have to deal with drive letters
    while (pathName < endPtr)
    {
        // find the first directory element?
        if (isPathDelimiter(*endPtr))
        {
            // extract the directory information, including the final delimiter
            // and return as a string object.
            return new_string(pathName, endPtr - pathName + 1);
        }
        endPtr--;
    }
    return OREF_NULL;      // not available
}


/**
 * Extract extension information from a file name.
 *
 * @param file   The input file name.  If this represents a real source file,
 *               this will be fully resolved.
 *
 * @return The extension portion of the file name.  If the file
 *         name does not include an extension portion, then
 *         OREF_NULL is returned.
 */
RexxString* SysFileSystem::extractExtension(RexxString *file)
{
    const char *pathName = file->getStringData();
    const char *endPtr = pathName + file->getLength() - 1;

    // scan backwards looking for a directory delimiter.  This name should
    // be fully qualified, so we don't have to deal with drive letters
    while (pathName < endPtr)
    {
        // find the first directory element?
        if (isPathDelimiter(*endPtr))
        {
            return OREF_NULL;    // found a directory portion before an extension...we're extensionless
        }
        // is this the extension dot?
        else if (*endPtr == '.')
        {
            // return everything from the period on.  Keeping the period on is a convenience.
            return new_string(endPtr);
        }
        endPtr--;
    }
    return OREF_NULL;      // not available
}


/**
 * Extract file information from a file name.
 *
 * @param file   The input file name.  If this represents a real source file,
 *               this will be fully resolved.
 *
 * @return The file portion of the file name.  If the file name
 *         does not include a directory portion, then the entire
 *         string is returned
 */
RexxString* SysFileSystem::extractFile(RexxString *file)
{
    const char *pathName = file->getStringData();
    const char *endPtr = pathName + file->getLength() - 1;

    // scan backwards looking for a directory delimiter.  This name should
    // be fully qualified, so we don't have to deal with drive letters
    while (pathName < endPtr)
    {
        // find the first directory element?
        if (isPathDelimiter(*endPtr))
        {
            // extract the directory information, including the final delimiter
            // and return as a string object.
            return new_string(endPtr);
        }
        endPtr--;
    }
    return file;     // this is all filename
}


/**
 * Test if a filename has an extension.
 *
 * @param name   The name to check.
 *
 * @return true if an extension was found on the file, false if there
 *         is no extension.
 */
bool SysFileSystem::hasExtension(const char *name)
{
    const char *endPtr = name + strlen(name) - 1;

    // scan backwards looking for a directory delimiter.  This name should
    // be fully qualified, so we don't have to deal with drive letters
    while (name < endPtr)
    {
        // find the first directory element?
        if (isPathDelimiter(*endPtr))
        {
            return false;        // found a directory portion before an extension...we're extensionless
        }
        // is this the extension dot?
        else if (*endPtr == '.')
        {
            // return everything from the period on.  Keeping the period on is a convenience.
            return true;
        }
        endPtr--;
    }
    return false;          // not available
}


/**
 * Test if a filename has a directory portion
 *
 * @param name   The name to check.
 *
 * @return true if a directory was found on the file, false if
 *         there is no directory.
 */
bool SysFileSystem::hasDirectory(const char *name)
{
    // hasDirectory() means we have enough absolute directory
    // information at the beginning to bypass performing path searches.
    // Names starting with "./" or "../" are relative: like any other relative
    // name, they are searched for in every directory of the search order, so
    // that "../name" is looked for in the parent of each of them.
#if defined(ORX_WASM)
    // a name with a root of the host's (a drive) is not searched for either;
    // one that starts with ~ is (a host's names have no ~)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->rootLength(name) > 0 || isPathDelimiter(name[0]);
    }
#endif
    return name[0] == '~' || isPathDelimiter(name[0]);
}


/**
 * Do a search for a single variation of a filename.
 *
 * @param name      The name to search for.
 * @param path      The path to search over (can be NULL)
 * @param extension A potential extension to add to the file name (can be NULL).
 * @param resolvedName
 *                  The buffer used to return the resolved file name.
 *
 * @return true if the file was located.  A true returns indicates the
 *         resolved file name has been placed in the provided buffer.
 */
bool SysFileSystem::searchName(const char *name, const char *path, const char *extension, FileNameBuffer &resolvedName)
{
    UnsafeBlock releaser;
    return primitiveSearchName(name, path, extension, resolvedName);
}


/**
 * Do a search for a single variation of a filename.
 *
 * @param name      The name to search for.
 * @param path      The path to search over
 * @param extension A potential extension to add to the file name (can be NULL).
 * @param resolvedName
 *                  The buffer used to return the resolved file name.
 *
 * @return true if the file was located.  A true returns indicates the
 *         resolved file name has been placed in the provided buffer.
 */
bool SysFileSystem::primitiveSearchName(const char *name, const char *path, const char *extension, FileNameBuffer &resolvedName)
{
    FileNameBuffer asIs, lower;
    asIs = name;
    lower = name;
    Utilities::strlower((char *)lower);
    // name may already be in lower case so we won't need a second iteration
    int iterations = strcmp((char *)asIs, (char *)lower) == 0 ? 1 : 2;

    // for each name, check in both the provided case and lower case.
    for (int i = 0; i < iterations; i++)
    {
        // construct the search name, potentially adding on an extension
        // we always keep the extension in the case provided.
        if (extension != NULL)
        {
            asIs += extension;
        }

        // do the direct search if this is qualified enough
        // if not, try to locate it along the path
        if (hasDirectory(asIs) ? checkCurrentFile(asIs, resolvedName) : searchPath(asIs, path, resolvedName))
        {
            return true;
        }
        // try again in lower case
        asIs = lower;
    }
    return false;
}


/**
 * Try to locate a file using just the raw name passed in, as
 * opposed to searching along a path for the name.
 *
 * @param name   The name to use for the search.
 * @param resolvedName
 *               The buffer for the returned name.
 *
 * @return true if the file was located, false otherwise.
 */
bool SysFileSystem::checkCurrentFile(const char *name, FileNameBuffer &resolvedName)
{
    resolvedName = name;
    // take care of any special conditions in the name structure
    // a failure here means an invalid name of some sort
    if (!canonicalizeName(resolvedName))
    {
        resolvedName = "";
        return false;
    }

    // this needs to exists and be a regular file
    struct stat64 dummy;
    if (stat64(resolvedName, &dummy) == 0 &&  S_ISREG(dummy.st_mode))
    {
        storedName(resolvedName);
        return true;
    }

    // not found
    resolvedName = "";
    return false;
}


/**
 * Do a path search for a file.
 *
 * @param name   The name to search for.
 * @param path   The search path to use.
 * @param resolvedName
 *               A buffer used for returning the resolved name.
 *
 * @return Returns true if the file was located.  If true, the resolvedName
 *         buffer will contain the returned name.
 */
bool SysFileSystem::searchPath(const char *name, const char *path, FileNameBuffer &resolvedName)
{
    // if we have enough absolute directory information at the beginning
    // we can bypass performing path searches.
    if (hasDirectory(name))
    {
        resolvedName = "";
        return checkCurrentFile(name, resolvedName);
    }

    // callers pass paths that came from getenv(), which returns NULL when the
    // variable is not set
    if (path == NULL)
    {
        resolvedName = "";
        return false;
    }

    // For each directory in the search path.
    //
    // The scan advances only after the current entry has been dealt with. It
    // used to advance and search in a single step, in the increment of a for
    // loop, which meant that on the last entry it moved p past the delimiter
    // and then called strchr() from there before the loop condition got a
    // chance to stop it. On that entry the delimiter marker was the terminating
    // NUL, so the search started one byte beyond the end of the string and read
    // memory the string does not own.
    //
    // Most allocators let that pass unnoticed. OpenBSD's does not, and the test
    // suite died there with a SIGSEGV inside strchr called from this function.
    // (':', or what the host separates lists with)
    const char listSeparator = *getPathSeparator();
    for (const char *p = path; *p != '\0'; )
    {
        const char *q = strchr(p, listSeparator);
        size_t subLength = (q == NULL) ? strlen(p) : (size_t)(q - p);

        // skip empty entries, the "::" in a path case
        if (subLength != 0)
        {
            resolvedName.set(p, subLength);
            if (!resolvedName.endsWith('/'))
            {
                resolvedName += '/';
            }
            resolvedName += name;

            // take care of any special conditions in the name structure
            // a failure here means an invalid name of some sort
            if (canonicalizeName(resolvedName))
            {
                struct stat64 dummy;
                if (stat64(resolvedName, &dummy) == 0)   /* If file is found,     */
                {
                    // this needs to be a regular file
                    if (S_ISREG(dummy.st_mode))
                    {
                        storedName(resolvedName);
                        return true;
                    }
                    resolvedName = "";
                    return false;
                }
            }
        }

        // the last entry has no delimiter after it
        if (q == NULL)
        {
            break;
        }
        p = q + 1;
    }
    resolvedName = "";
    return false;
}


/**
 * resolve the user home directory portion of a file name
 *
 * @param name       The current working name. This is updated in place.
 * @param nameLength The length of the working buffer
 *
 * @return true if this was valid enough to normalize.
 */
bool SysFileSystem::resolveTilde(FileNameBuffer &name)
{
    // save a copy of the name
    AutoFileNameBuffer tempName(name);

    // does it start with the user home marker?
    // this is the typical case.  This is a directory based off of
    // the current users home directory.
    if (name.at(1) == '\0' || isPathDelimiter(name.at(1)))
    {
        // save everything after the first character
        tempName = ((const char *)name) + 1;
        // start with the home directory
        const char *home = getenv("HOME");
        // without HOME the name cannot be resolved, as for an unknown user
        if (home == NULL)
        {
            return false;
        }
        name = home;
        // We don't need to add a slash : If we have "~" alone, then no final slash expected (same as for "~user"). If "~/..." then we have the slash already
        name += (const char *)tempName;
    }
    else
    {
        // referencing a file in some other user's home directory.
        // we need to extract the username and resolve that home directory

        AutoFileNameBuffer userName(name);
        // copy the whole original name into the temporary
        tempName = (const char *)name;

        // look for the start of a directory
        const char *slash = strchr((const char *)tempName, '/');
        // if there is a directory after the username, we need
        // to copy just the name piece
        if (slash != NULL)
        {
            size_t nameLen = slash - ((const char *)tempName) - 1;
            userName.set(((const char *)tempName) + 1, nameLen);
        }
        // all username, just copy
        else
        {
            userName = ((const char *)tempName) + 1;
        }

        // see if we can retrieve the information
        struct passwd *ppwd = getpwnam(userName);
        if (ppwd == NULL)
        {
            // this is not valid without user information, so just fail the operation
            // if we can't get this.
            return false;                    /* nothing happend            */
        }
        // copy the home dir
        name = ppwd->pw_dir;
        // if we have a directory after the username, copy the whole thing
        // from that point
        if (slash != NULL)
        {
            name += slash;
        }
    }
    return true;
}



/**
 * Process a file name to add the current working directory
 * or the home directory, as needed, then remove all of the
 * . and .. elements.
 *
 * @param name   The current working name.
 *
 * @return true if this was valid enough to normalize.
 */
bool SysFileSystem::canonicalizeName(FileNameBuffer &name)
{
    // the nullstring is an invalid filename; nothing we can do here
    if (name.isEmpty())
    {
        return false;
    }

#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->canonicalize(name);
    }
#endif

    // does it start with the user home marker?
    if (name.startsWith('~'))
    {
        resolveTilde(name);
    }
    // if we're not starting with root, we need to add the
    // current working directory.  This will also handle the
    // "." and ".." cases, which will be removed by the canonicalization
    // process.
    else if (!name.startsWith('/'))
    {
        // copy the name
        FileNameBuffer tempName = name;

        // get the current directory in the name buffer
        if (!getCurrentDirectory(name))
        {
            return false;
        }
        name += '/';
        name += tempName;
    }

    // NOTE:  realpath() is more portable than canonicalize_file_name().
    // However, they both have problems in that they both fail if the file does
    // not exist.  There are a number of places where the interpreter needs to
    // canonicalize a path name whether the file exists or not.  So we use our
    // own function to normalize the name.
    FileNameBuffer tempName;

    if (normalizePathName(name, tempName))
    {
        name = tempName;
        return true;
    }
    return false;
}


/**
 * Normalize an absolute Unix path name.  Removes duplicate slashes, resolves
 * and removes ./ or ../  A trailing slash is kept only if the name ended with
 * one.  This works for any path name, whether the resovled name exists or not.
 *
 * @param name      The path name to normalize.
 * @param resolved  On success the normalized name is returned here.
 *
 * @return True on success, otherwise false.
 *
 * @assumes  Name is null-terminated and that resolved is an adequate buffer.
 */
bool SysFileSystem::normalizePathName(const char *name, FileNameBuffer &resolvedName)
{
    // Path name has to be absolute.
    if (*name != '/')
    {
        return false;
    }

    // we copy caracter-by-character
    size_t dest = 0;
    resolvedName.at(dest) = '/';

    // For each character in the path name, decide whether, and where, to copy.
    for (const char *p = name; *p != '\0'; p++)
    {
        if (*p == '/')
        {
            if (resolvedName.at(dest) == '/')
            {
                // Remove double "/"
                continue;
            }
            resolvedName.at(++dest) = *p;
        }
        else if (*p == '.')
        {
            if (resolvedName.at(dest) == '/')
            {
                char next = *(p + 1);
                if (next == '\0' || next == '/')
                {
                    // Don't copy the ".", if at the end, the trailing "/" will
                    // be removed in the final step. If it is: "./", the double
                    // "//" will be removed in the next iteration.
                    continue;
                }
                else if (next == '.')
                {
                    // We have "..", but we don't do anything unless the next
                    // position is a "/" or the end.  (In case of a file like:
                    // ..my.file)
                    next = *(p + 2);
                    if (next == '\0' || next == '/')
                    {
                        p++;
                        // Drop the last name copied: go back to the slash
                        // before it, unless we are at the root of the file
                        // system.
                        if (dest > 0)
                        {
                            dest--;
                            while (dest > 0 && resolvedName.at(dest) != '/')
                            {
                                dest--;
                            }
                        }
                        continue;
                    }
                }
                resolvedName.at(++dest) = *p;
            }
            else
            {
                resolvedName.at(++dest) = *p;
            }
        }
        else
        {
            resolvedName.at(++dest) = *p;
        }
    }

    // Terminate. Where, depends on several things.
    if (resolvedName.at(dest) == '/' && dest != 0)
    {
        // if the name ended with a slash, keep one: "file/" names a
        // directory, and must not be taken for "file"
        if (name[strlen(name) - 1] == '/')
        {
            resolvedName.at(++dest) = '\0';
        }
        else
        {
            // overwrite a trailing slash
            resolvedName.at(dest) = '\0';
        }
    }
    else
    {
        resolvedName.at(++dest) = '\0';
    }
    return true;
}


/**
 * Delete a file from the file system.
 *
 * @param name   The fully qualified name of the file.
 *
 * @return The return code from the delete operation.
 */
int SysFileSystem::deleteFile(const char *name)
{
#if defined(ORX_WASM)
    // a host whose file names are its own may have its own rules
    if (hostFileNames() != NULL)
    {
        int result = hostFileNames()->checkDelete(name);
        if (result >= 0)
        {
            return result;
        }
    }
#endif
    // only delete files if we have write permission.  A symbolic link is
    // deleted itself, whatever it names, and whether that exists or not.
    if (!isLink(name) && !canWrite(name))
    {
        return errno;
    }
    return unlink(name) == 0 ? 0 : errno;
}

/**
 * Delete a directory from the file system.
 *
 * @param name   The name of the target directory.
 *
 * @return The return code from the delete operation.
 */
int SysFileSystem::deleteDirectory(const char *name)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->removeDirectory(name);
    }
#endif
    return remove(name) == 0 ? 0 : errno;
}


/**
 * Test if a given file name is for a directory.
 *
 * @param name   The target name.
 *
 * @return true if the file is a directory, false for any other
 *         type of entity.
 */
bool SysFileSystem::isDirectory(const char *name)
{
    struct stat64 finfo;                 /* return buf for the finfo   */

    int rc = stat64(name, &finfo);       /* read the info about it     */
    return rc == 0 && S_ISDIR(finfo.st_mode);
}


/**
 * Test is a file is read only.
 *
 * @param name   The target file name.
 *
 * @return true if the file is marked as read-only.
 */
bool SysFileSystem::isReadOnly(const char *name)
{
    return access(name, W_OK) != 0 && access(name, R_OK) == 0;
}


/**
 * Test is a file is readable .
 *
 * @param name   The target file name.
 *
 * @return true if the file can be read.
 */
bool SysFileSystem::canRead(const char *name)
{
#if defined(ORX_WASM)
    // a host whose file names are its own may have its own rules
    if (hostFileNames() != NULL)
    {
        int result = hostFileNames()->canRead(name);
        if (result >= 0)
        {
            return result == 1;
        }
    }
#endif
    return access(name, R_OK) == 0;
}



/**
 * Test if a file is marked as write-only.
 *
 * @param name   The target file name.
 *
 * @return true if the file is only writeable.  false if read
 *         operations are permitted.
 */
bool SysFileSystem::isWriteOnly(const char *name)
{
    return access(name, R_OK) != 0 && access(name, W_OK) == 0;
}


/**
 * Test if the process can write to the file. This is not the
 * same as being read only
 *
 * @param name   The target file name.
 *
 * @return true if the file is only writeable.  false if read
 *         operations are permitted.
 */
bool SysFileSystem::canWrite(const char *name)
{
#if defined(ORX_WASM)
    // a host whose file names are its own may have its own rules
    if (hostFileNames() != NULL)
    {
        int result = hostFileNames()->canWrite(name);
        if (result >= 0)
        {
            return result == 1;
        }
    }
#endif
    return access(name, W_OK) == 0;
}



/**
 * Test if a give file name is for a real file (not
 * a directory).
 *
 * @param name   The target file name.
 *
 * @return true if the file is a real file, false if some other
 *         filesystem entity.
 */
bool SysFileSystem::isFile(const char *name)
{
    struct stat64 finfo;                 /* return buf for the finfo   */

#if defined(ORX_WASM)
    // a host where a symbolic link is not the file it names
    if (hostFileNames() != NULL && hostFileNames()->linksAreEntries() && isLink(name))
    {
        return false;
    }
#endif
    int rc = stat64(name, &finfo);       /* read the info about it     */
    return rc == 0 && (S_ISREG(finfo.st_mode) || S_ISBLK(finfo.st_mode));
}


/**
 * Test if a file or directory exists using a fully qualified name.
 *
 * @param name   The target file or directory name.
 *
 * @return True if the file or directory exists, false if it is unknown.
 */
bool SysFileSystem::exists(const char *name)
{
    struct stat64 finfo;                 /* return buf for the finfo   */

#if defined(ORX_WASM)
    // a host where a symbolic link exists whether what it names does or not
    if (hostFileNames() != NULL && hostFileNames()->linksAreEntries() && isLink(name))
    {
        return true;
    }
#endif
    int rc = stat64(name, &finfo);       /* read the info about it     */
    return rc == 0;
}


/**
 * Determine if the given file is a symbolic link to another file.
 *
 * @param name   The file name.
 *
 * @return True if the file is considered a link, false if this is the real
 *         file object.
 */
bool SysFileSystem::isLink(const char *name)
{
    struct stat64 finfo;                   /* return buf for the finfo   */

    int rc = lstat64(name, &finfo);        /* read the info about it     */
    return rc == 0 && S_ISLNK(finfo.st_mode);
}


/**
 * helper function to convert UTC time to local time.
 *
 * @param utc    Calendar time (UTC) in seconds elapsed since 1970-01-01T00:00:00Z.
 * @param loc    Local time in microseconds since 0001-01-01T00:00:00.
 *
 * @return true if local time can be converted to UTC, false otherwise.
 */
bool utcToLocal(time_t utc, int64_t *loc)
{
    struct tm gmt, local;
    int64_t offset;

    // to calculate the UTC offset (including DST) we subtract the
    // localtime() timestamp from the gmtime() timestamp
    if (gmtime_r(&utc, &gmt) == NULL ||
        localtime_r(&utc, &local) == NULL)
    {
        return false;
    }

    // if both local and UTC timestamps fall on the same day, this is the UTC/DST offset
    offset = ((local.tm_hour - gmt.tm_hour) * 60
            + (local.tm_min - gmt.tm_min)) * 60
             + local.tm_sec - gmt.tm_sec;

    // if the local day is earlier than its UTC counterpart, we're dealing with
    // a negative UTC/DST offset which extends into the prior day
    // we'll have to subtract a full day from 'offset' to compensate
    if (local.tm_year < gmt.tm_year ||
       (local.tm_year == gmt.tm_year && local.tm_yday < gmt.tm_yday))
    {
        offset -= 24 * 3600;
    }

    // similar to above, if we're dealing with a positive UTC/DST offset extending
    // into the next day, we'll have to add a full day to 'offset' to compensate
    if (local.tm_year > gmt.tm_year ||
       (local.tm_year == gmt.tm_year && local.tm_yday > gmt.tm_yday))
    {
        offset += 24 * 3600;
    }

    // time_t shouldn't be cast to int64_t, but seems to be no way around
    *loc = (int64_t)utc + offset + StatEpoch;
    return true;
}


/**
 * helper function to convert local time to UTC time.
 *
 * @param time   Local time in microseconds since 0001-01-01T00:00:00.
 * @param utc    Calendar time (UTC) in seconds elapsed since 1970-01-01T00:00:00Z.
 *
 * @return true if local time can be converted to UTC, false otherwise.
 */
bool localToUtc(int64_t loc, time_t *utc)
{
    struct tm local;
    time_t seconds;

    // we shouldn't convert int64_t to time_t, but seems to be no way around
    seconds = loc / 1000000 - StatEpoch;
    // (mis-)use gmtime() to break our local time into its components
    if (gmtime_r(&seconds, &local) == NULL)
    {
        return false;
    }

    local.tm_isdst = -1; // mktime determines whether DST is in effect
    *utc = mktime(&local);
    // If mktime() fails it returns (time_t)-1, but -1 might also be the
    // valid date 1969-12-31T23:59:59Z.  But as we may have a timezone
    // shift of +/- 12 (or even more) hours, we have no reliable way of
    // distinguishing those cases.  So we'll accept -1 as valid if the
    // date was either 1969-12-31 or 1970-01-01.
    return *utc != (time_t)-1 ||
      (local.tm_year == 1969 - 1900 && local.tm_mon == 12 - 1 && local.tm_mday == 31) ||
      (local.tm_year == 1970 - 1900 && local.tm_mon == 1 - 1 && local.tm_mday == 1);
}


/**
 * Get the last modified file date as a file time value.
 *
 * @param name   The target name.
 *
 * @return the file time value for the modified date, or -999999999999999999
 *         for any errors.  The time is returned in microseconds.
 */
int64_t SysFileSystem::getLastModifiedDate(const char *name)
{
    struct stat64 st;
    int64_t temp;

    if (stat64(name, &st) || !utcToLocal(st.st_mtime, &temp))
    {
        return NoTimeStamp;
    }
    temp *= 1000000;

    // add microseconds, if available
#ifdef HAVE_STAT_ST_MTIM
    temp += st.st_mtim.tv_nsec / 1000;
#elif defined HAVE_STAT_ST_MTIMESPEC
    temp += st.st_mtimespec.tv_nsec / 1000;
#endif

    return temp;
}


/**
 * Get the file last access date as a file time value.
 *
 * @param name   The target name.
 *
 * @return the file time value for the modified date, or -999999999999999999
 *         for any errors.  The time is returned in microseconds.
 */
int64_t SysFileSystem::getLastAccessDate(const char *name)
{
    struct stat64 st;
    int64_t temp;

    if (stat64(name, &st) || !utcToLocal(st.st_atime, &temp))
    {
        return NoTimeStamp;
    }
    temp *= 1000000;

    // add microseconds, if available
#ifdef HAVE_STAT_ST_MTIM
    temp += st.st_atim.tv_nsec / 1000;
#elif defined HAVE_STAT_ST_MTIMESPEC
    temp += st.st_atimespec.tv_nsec / 1000;
#endif

    return temp;
}


/**
 * Retrieve the size of a file.
 *
 * @param name   The name of the target file.
 *
 * @return the 64-bit file size.
 */
uint64_t SysFileSystem::getFileLength(const char *name)
{
    struct stat64 st;
    if (stat64(name, &st) != 0)
    {
        return 0;
    }
    return st.st_size;
}


/**
 * Create a directory in the file system.
 *
 * @param name   The target name.
 *
 * @return The success/failure flag.
 */
bool SysFileSystem::makeDirectory(const char *name)
{
    return mkdir(name, S_IRWXU | S_IRWXG | S_IRWXO) != -1;
}


/**
 * Test if a given file or directory is hidden.
 *
 * @param name   The target name.
 *
 * @return true if the file or directory is hidden, false otherwise.
 */
bool SysFileSystem::isHidden(const char *name)
{
    // it must exist
    if (!exists(name))
    {
        return false;
    }
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->isHidden(name) == 1;
    }
#endif

    size_t length = strlen(name);
    for (size_t index = length - 1; index > 0; index--)
    {
        if (name[index] == '.' && (index > 0 && isPathDelimiter(name[index - 1])))
        {
            return true;
        }
    }

    return false;
}


#if defined(ORX_WASM)
/**
 * Whether a given file or directory is hidden, when a host may not be able
 * to tell (SysFileSystemHosted.hpp): .File~isHidden says so, rather than
 * "not hidden".
 *
 * @param name   The target name.
 *
 * @return 1 hidden, 0 not hidden (or it does not exist), -1 the host cannot
 *         tell.
 */
int SysFileSystem::hiddenAttribute(const char *name)
{
    if (!exists(name))
    {
        return 0;
    }
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->isHidden(name);
    }
    return isHidden(name) ? 1 : 0;
}
#endif


/**
 * Set the last modified date for a file.
 *
 * @param name   The file or directory name.
 * @param time   The new file time in local time given as
 *               microseconds since 0001-01-01T00:00:00
 *
 * @return true if the filedate was set correctly, false otherwise.
 */
bool SysFileSystem::setLastModifiedDate(const char *name, int64_t time)
{
    struct stat64 st;
    time_t utc;
    struct timeval times[2];
    if (stat64(name, &st) != 0)
    {
        return false;
    }

    // get microseconds, if available
    int64_t usec_a = 0;
#ifdef HAVE_STAT_ST_MTIM
    usec_a = st.st_atim.tv_nsec / 1000;
#elif defined HAVE_STAT_ST_MTIMESPEC
    usec_a = st.st_atimespec.tv_nsec / 1000;
#endif

    times[0].tv_sec = st.st_atime;
    times[0].tv_usec = usec_a;

    if (!localToUtc(time, &utc))
    {
        return false;
    }
    times[1].tv_sec = utc;
    times[1].tv_usec = time % 1000000;
    return utimes(name, times) == 0;
}


/**
 * Set the last access date for a file.
 *
 * @param name   The target name.
 * @param time   The new file time (in ticks).
 *
 * @return true if the filedate was set correctly, false otherwise.
 */
bool SysFileSystem::setLastAccessDate(const char *name, int64_t time)
{
    struct stat64 st;
    time_t utc;
    struct timeval times[2];
    if (stat64(name, &st) != 0)
    {
        return false;
    }

    // get microseconds, if available
    int64_t usec_m = 0;
#ifdef HAVE_STAT_ST_MTIM
    usec_m = st.st_mtim.tv_nsec / 1000;
#elif defined HAVE_STAT_ST_MTIMESPEC
    usec_m = st.st_mtimespec.tv_nsec / 1000;
#endif

    times[1].tv_sec = st.st_mtime;
    times[1].tv_usec = usec_m;

    if (!localToUtc(time, &utc))
    {
        return false;
    }
    times[0].tv_sec = utc;
    times[0].tv_usec = time % 1000000;
    return utimes(name, times) == 0;
}



/**
 * Change the permissions of a file or directory. The name is looked up only
 * once: it may be a symbolic link that somebody else changes between reading
 * the mode and setting it, and then one file would get the mode of another.
 *
 * @param name   The target name.
 * @param clear  The permissions to take away.
 * @param set    The permissions to give.
 *
 * @return true if the permissions were changed, false otherwise.
 */
static bool changePermissions(const char *name, mode_t clear, mode_t set)
{
    struct stat64 buffer;
#if !defined(ORX_WASM)
#if defined(__linux__) && defined(O_PATH)
    {
        // this needs no permission for the file itself, and does not really open
        // it. fchmod() refuses such a descriptor, but its name in /proc works.
        AutoClose handle = open64(name, O_PATH | O_CLOEXEC);
        if (handle == -1 || fstat64(handle, &buffer) != 0)
        {
            return false;
        }
        char handleName[64];
        snprintf(handleName, sizeof(handleName), "/proc/self/fd/%d", (int)handle);
        if (chmod(handleName, (buffer.st_mode & ~clear) | set) == 0)
        {
            return true;
        }
        // without /proc, go on as on the other systems
        if (errno != ENOENT)
        {
            return false;
        }
    }
#endif
    // O_NONBLOCK, because opening a named pipe would wait for its other end
    AutoClose handle = open64(name, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (handle == -1)
    {
        // whoever can change a symbolic link can also make this fail, with a
        // link to nothing or to a socket: only a file that may not be read
        // goes on
        if (errno != EACCES)
        {
            return false;
        }
        handle = open64(name, O_WRONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    }
    if (handle != -1)
    {
        return fstat64(handle, &buffer) == 0 && fchmod(handle, (buffer.st_mode & ~clear) | set) == 0;
    }
#endif
    // what cannot be opened, such as a file that its owner can neither read nor
    // write, can only be changed by name
    if (stat64(name, &buffer) != 0)
    {
        return false;
    }
#if !defined(ORX_WASM)
    // never take the mode from a file of somebody else, nor from one that its
    // owner can read: that one would have been opened, so the name is now
    // another file
    if (buffer.st_uid != geteuid() || (buffer.st_mode & S_IRUSR) != 0)
    {
        errno = EPERM;
        return false;
    }
#endif
    return chmod(name, (buffer.st_mode & ~clear) | set) == 0;
}


/**
 * Set the read-only attribute on a file or directory.
 *
 * @param name   The target name.
 *
 * @return true if the attribute was set, false otherwise.
 */
bool SysFileSystem::setFileReadOnly(const char *name)
{
    // this really turns off the write permissions
    return changePermissions(name, S_IWUSR | S_IWGRP | S_IWOTH, 0);
}


/**
 * Set the write attribute on a file or directory (for its owner).
 *
 * @param name   The target name.
 *
 * @return true if the attribute was set, false otherwise.
 */
bool SysFileSystem::setFileWritable(const char *name)
{
    // only the owner gets write permission: opening the file to its group or to
    // everybody is never what clearing the read-only attribute asks for (and
    // the name may be a symbolic link that somebody else has made)
    return changePermissions(name, 0, S_IWUSR);
}



/**
 * indicate whether the file system is case sensitive.
 *
 * @return true if root (/) is case-sensitive.
 */
bool SysFileSystem::isCaseSensitive()
{
    return isCaseSensitive("/");
}


/**
 * test if an individual file is a case sensitive name
 *
 * Most Unix file systems by default are case-sensitive (with the exception
 * of e. g. Darwin).  But since Linux kernel 5.2 a per-directory
 * case-insensitivity is supported on ext4 file systems.
 * On Darwin, partitions may be configured to be case *sensitive*.
 *
 * @return true if the given file is located within a case-sensitive directory.
 */
bool SysFileSystem::isCaseSensitive(const char *name)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->isCaseSensitive(name);
    }
#endif
#if defined HAVE_PC_CASE_SENSITIVE || defined HAVE_FS_CASEFOLD_FL
    AutoFree tmp = strdup(name);

    while (!SysFileSystem::exists(tmp))
    {
        size_t len = strlen(tmp);
        // scan backwards to find the previous directory delimiter
        for (; len > 0; len--)
        {
            // is this the directory delimiter?
            if (tmp[len] == '/')
            {
                tmp[len] = '\0';
                break;
            }
        }
        // ugly hack . . . to preserve the "/"
        if (len == 0)
        {
            tmp[len + 1] = '\0';
            break;
        }
    }

    // at this point the tmp variable contains something that exists
#endif

#if defined HAVE_PC_CASE_SENSITIVE
    // Darwin supports case *sensitive* partitions
    long res = pathconf(tmp, _PC_CASE_SENSITIVE);
    if (res != -1)
    {
        return (res == 1);
    }
    // any error means this value is not supported for this file system
    // so the result is most likely true (unix standard)

#elif defined HAVE_FS_CASEFOLD_FL
    // Linux kernel 5.2 now supports per-directory case-insensitivity on
    // ext4 file systems
    int attr = 0;
    int fd = open(tmp, O_RDONLY | O_NONBLOCK);
    if (fd >= 0)
    {
        ioctl(fd, FS_IOC_GETFLAGS, &attr);
        close(fd);
        return (attr & FS_CASEFOLD_FL) == 0;
    }
    // non-determined, just return true
#endif

    return true;
}


/**
 * Retrieve the file system root elements.  On Windows,
 * each of the drives is a root element.
 *
 * @return The number of roots located.
 */
int SysFileSystem::getRoots(FileNameBuffer &roots)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->roots(roots);
    }
#endif
    // just one root to return
    roots = "/";
    return 1;
}


/**
 * Return the separator used for separating path names.
 *
 * @return The ASCII-Z version of the path separator.
 */
const char* SysFileSystem::getSeparator()
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->separator();
    }
#endif
    return "/";
}


/**
 * Return the separator used for separating search path elements
 *
 * @return The ASCII-Z version of the path separator.
 */
const char* SysFileSystem::getPathSeparator()
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->listSeparator();
    }
#endif
    return ":";
}


/**
 * Return the string used as a line-end separator.
 *
 * @return The ASCII-Z version of the line end sequence.
 */
const char* SysFileSystem::getLineEnd()
{
#if defined(ORX_WASM)
    // the host's (SysWasmHost.hpp)
    if (orxWasmLineEnd != NULL && orxWasmLineEnd() != NULL)
    {
        return orxWasmLineEnd();
    }
#endif
    return "\n";
}


/**
 * Retrieve the current working directory into a FileNameBuffer.
 *
 * @param directory The return directory name.
 *
 * @return true if this was retrieved, false otherwise.
 */
bool SysFileSystem::getCurrentDirectory(FileNameBuffer &directory)
{
    while (true)
    {
        if (getcwd(directory, directory.capacity()) != NULL)
        {
#if defined(ORX_WASM)
            if (hostFileNames() != NULL)
            {
                hostFileNames()->fromHost(directory);
            }
#endif
            return true;
        }
        // erange indicates the buffer was too small. Anything else is a
        // full failure
        if (errno != ERANGE)
        {
            return false;
        }

        // expand by an arbitrary amount.
        directory.expandCapacity(256);
    }
}


/**
 * Set the current working directory
 *
 * @param directory The new directory set.
 *
 * @return True if this worked, false for any failures
 */
bool SysFileSystem::setCurrentDirectory(const char *directory)
{
    return chdir(directory) == 0;
}



/**
 * Check to see if two paths are identical
 *
 * @param path1  The the first path to check
 * @param path2  The second path to check.
 *
 * @return true if these paths map to the same existing file, false if they are distinct.
 */
bool samePaths(const char *path1, const char *path2)
{
#if defined(ORX_WASM)
    // a host that knows (Windows: the files' identifiers) says
    if (orxWasmSameFile != NULL)
    {
        int same = orxWasmSameFile(path1, path2);
        if (same >= 0)
        {
            return same == 1;
        }
    }
#endif
    AutoFree actualPath1 = SysProcess::realPath(path1);

    // realpath() gives a NULL return if the file does not exist. For this operation
    // at least one of the file must exist. If either does not exist, they cannot be bad.
    if (actualPath1 == NULL)
    {
        return false;
    }

    AutoFree actualPath2 = SysProcess::realPath(path2);

    if (actualPath2 == NULL)
    {
        return false;
    }

    // and compare them. Note that if we have a file in a case-insensitive file
    // system, we need to perform a caseless compare.
    if (!SysFileSystem::isCaseSensitive(actualPath1))
    {
        return strcasecmp((const char *)actualPath1, (const char *)actualPath2) == 0;
    }
    else
    {
        return strcmp((const char *)actualPath1, (const char *)actualPath2) == 0;
    }
}


/**
 * Copy a file to another file location with dereferencing of symbolic links.
 *  If the source file is a symbolic link, the actual file copied is the target of the symbolic link.
 *  If the destination file already exists and is a symbolic link, the target of the symbolic link is overwritten by the source file.
 * If the destination file does not exist then it is created with the access mode of the source file (if possible).
 *
 * @param fromFile The file we're copying from.
 * @param toFile   The file we're copying to
 * @param preserveTimestamps
 *                 if true, the copied file will have the same timestamps.
 * @param preserveMode
 *                 If true, the file modes are preserved in the new file.
 *
 * @return 0 if successful, or an error code for any failure.
 */
int copyFileDereferenceSymbolicLinks(const char *fromFile, const char *toFile, bool preserveTimestamps, bool preserveMode)
{
    // first verify we're not trying to copy a file onto itself.
    if (samePaths(fromFile, toFile))
    {
        return EEXIST;
    }

    // the from file must exist and we must be able to open it for reading
    AutoClose fromHandle = open64(fromFile, O_RDONLY);
    if (fromHandle == -1)
    {
        return errno;
    }
    // from here on, ask the open files and not their names: somebody else may
    // give a name to another file while we are copying
    struct stat64 fromStat;
    if (fstat64(fromHandle, &fromStat) == -1)
    {
        return errno;
    }

    // opening the target empties it, so check first what would make the copy
    // fail after that: a directory can be opened, but not read
    if (S_ISDIR(fromStat.st_mode))
    {
        return EISDIR;
    }

    // and we need to be able to
    struct stat64 toStat;
    bool toFileCreated = (stat64(toFile, &toStat) == -1);
    // two different names can still be the same file (hard links)
    if (!toFileCreated && fromStat.st_dev == toStat.st_dev && fromStat.st_ino == toStat.st_ino)
    {
        return EEXIST;
    }
    // a new file never has more permissions than the original, not even while
    // it is being copied
    AutoClose toHandle = open64(toFile, O_WRONLY | O_CREAT | O_TRUNC, fromStat.st_mode & 0777);
    if (toHandle == -1)
    {
        return errno;
    }


    char buffer[4096];          // a buffer of reasonable size for copying
    while (1)
    {
        int count = read(fromHandle, &buffer, sizeof(buffer));
        if (count == -1)
        {
            return errno;
        }
        if (count == 0)
        {
            break; // EOF
        }
        if (write(toHandle, buffer, count) == -1)
        {
            return errno;
        }
    }

    // if asked to preserve the timestamps, then
    // copy the stat information from the from file.
    // NB, the access time is the last access before this copy operation.
    if (preserveTimestamps)
    {
#if defined(ORX_WASM)
        struct utimbuf timebuf;
        timebuf.actime = fromStat.st_atime;
        timebuf.modtime = fromStat.st_mtime;
        utime(toFile, &timebuf);
#else
        struct timespec times[2];
        times[0].tv_sec = fromStat.st_atime;
        times[0].tv_nsec = 0;
        times[1].tv_sec = fromStat.st_mtime;
        times[1].tv_nsec = 0;
        futimens(toHandle, times);
#endif
    }

    // if we created this file or preserveMode was specified,
    // set the mode to the same as the from file, without the set-user-id and
    // set-group-id bits: the copy belongs to whoever makes it, and would be a
    // program that runs as that user.
    if (toFileCreated || preserveMode)
    {
#if defined(ORX_WASM)
        chmod(toFile, fromStat.st_mode & ~(S_ISUID | S_ISGID));
#else
        fchmod(toHandle, fromStat.st_mode & ~(S_ISUID | S_ISGID));
#endif
    }

    if (fromHandle.close() == -1)
    {
        return errno;
    }
    if (toHandle.close() == -1)
    {
        return errno;
    }
    return 0;
}


/*
Returns a new filename whose directory path is the same as filename's directory
and that is not the same as the name of an existing file in this directory.
Used to temporarily rename a file in place (i.e. in its directory).
This new filename must be freed when no longer needed.
*/
char* temporaryFilename(const char *filename, int &errInfo)
{
    // the callers test errInfo, not the result
    errInfo = 0;
    // allocate a buffer large enough to hold the file name plus the extra characters
    // we add to the end.
    size_t fullLength = strlen(filename) + 8;
    char *tempFileName = (char *)malloc(fullLength);
    if (tempFileName == NULL)
    {
        errInfo = ENOMEM;
        return NULL;
    }

    // generate a random starting point
    srand((int)time(NULL));
    size_t num = rand();
    // we only handle the lower six digits
    num = num % 1000000;
    size_t start = num;

    while (true)
    {
        // append 6 random digits to the base file name
        snprintf(tempFileName, fullLength, "%s%06zu", filename, num);

        // if there's no matching file, we're finished.
        if (!SysFileSystem::fileExists(tempFileName))
        {
            return tempFileName;
        }

        // generate a new number for filling in the name
        num = (num + 1) % 1000000;

        // if we've wrapped around to where we started, time to give up
        if (num == start)
        {
            free(tempFileName);
            errInfo = EEXIST;
            return NULL;
        }
    }
}


/**
 * Copy a file without dereferencing the symbolic links.
 *  If the source file is a symbolic link, the actual file copied is the symbolic link itself.
 *  If the destination file already exists and is a symbolic link, the target of the symbolic link is not overwritten by the source file.
 *
 * again, the source and the target cannot be the same
 *
 * @param fromFile The file to copy from.
 * @param toFile   The file to copy to
 * @param force    Force the rename if the target exists as a symbolic link
 * @param preserveTimestamps
 *                 preserve the time stamps (if possible)
 * @param preserveMode
 *                 Preserve the file mode (if possible)
 *
 * @return 0 if successful, or the appropriate error code.
 */
int copyFileDontDereferenceSymbolicLinks(const char *fromFile, const char *toFile, bool force, bool preserveTimestamps, bool preserveMode)
{
    // again, the source and the target cannot be the same
    if (samePaths(fromFile, toFile))
    {
        return EEXIST;
    }

    struct stat64 fromStat;
    if (lstat64(fromFile, &fromStat) == -1)
    {
        return errno;
    }

    // remember if we are copying from a symbolic link
    bool fromFileIsSymbolicLink = S_ISLNK(fromStat.st_mode);

    // and also get the link state for the copy target.
    struct stat64 toStat;
    bool toFileExists = (lstat64(toFile, &toStat) == 0);
    bool toFileIsSymbolicLink = (toFileExists && S_ISLNK(toStat.st_mode));

    AutoFree toFileNewname;

    // if we have an existing file and either is a symbolic link, we need to
    // create a temporary file.
    if (toFileExists && (fromFileIsSymbolicLink || toFileIsSymbolicLink))
    {
        // Must remove toFile when fromFile is a symbolic link, to let copy the link.
        // Must remove toFile when toFile is a symbolic link, to not follow the link.
        // But do that safely : first rename toFile, then do the copy and finally remove the renamed toFile.
        if (force == false)
        {
            return EEXIST; // Not allowed by caller to remove it
        }
        int errInfo;
        // create a temporary file name in the same path location as the toFile
        toFileNewname = temporaryFilename(toFile, errInfo);
        if (errInfo != 0)
        {
            return errInfo;
        }
    }

    // we are dealing with a symbolic link for the source. We are going to create the target as
    // a symbolic link back to the original file rather than copy the data
    if (fromFileIsSymbolicLink)
    {
        off_t pathSize = fromStat.st_size; // The length in bytes of the pathname contained in the symbolic link
        AutoFree pathBuffer = (char *)malloc(pathSize + 1);
        if (pathBuffer == NULL)
        {
            return errno;
        }
        if (readlink(fromFile, pathBuffer, pathSize) == -1)
        {
            return errno;
        }
        pathBuffer[pathSize] = '\0';

        // if the target file exists, rename to the temporary file name (if we can)
        if (toFileNewname != NULL && rename(toFile, toFileNewname) == -1)
        {
            return errno;
        }

        // Now create a symbolic link between the linked name and the target file.
        if (symlink(pathBuffer, toFile) == -1)
        {
            int errInfo = errno;
            // Undo the renaming
            if (toFileNewname != NULL)
            {
                rename(toFileNewname, toFile);
            }
            return errInfo;
        }
        // Note : there is no API to preserve the timestamps and mode of a symbolic link
    }
    else
    {
        // do we need to rename the target?
        if (toFileNewname != NULL && rename(toFile, toFileNewname) == -1)
        {
            return errno;
        }

        // this is a real copy operation
        int errInfo = copyFileDereferenceSymbolicLinks(fromFile, toFile, preserveTimestamps, preserveMode);
        if (errInfo != 0)
        {
            // Undo the renaming
            if (toFileNewname != NULL)
            {
                rename(toFileNewname, toFile);
            }
            return errInfo;
        }
    }

    // The copy has been done, now can remove the backup
    if (toFileNewname != NULL)
    {
        unlink(toFileNewname);
    }
    return 0;

}


/**
 * Implementation of a copy file operation.
 *
 * @param fromFile The from file of the copy operation
 * @param toFile   The to file of the copy operation.
 *
 * @return Any error codes.
 */
int SysFileSystem::copyFile(const char *fromFile, const char *toFile)
{
    // this is a direct copy operation. We preserve the timestamps, but not
    // the mode.
#if defined(ORX_WASM)
    // a host whose file names are its own may have its own rules
    if (hostFileNames() != NULL)
    {
        int result = hostFileNames()->checkCopy(fromFile, toFile);
        if (result >= 0)
        {
            return result;
        }
    }
#endif
    return copyFileDereferenceSymbolicLinks(fromFile, toFile, true, false);
}


/**
 * Move a file from one location to another. This is typically just a rename, but if necessary, the file will be copied and the original unlinked.
 *
 * @param fromFile The file we're copying from.
 * @param toFile   The target file.
 *
 * @return 0 if this was successful, otherwise the system error code.
 */
int SysFileSystem::moveFile(const char *fromFile, const char *toFile)
{
#if defined(ORX_WASM)
    // a host whose file names are its own may have its own rules
    if (hostFileNames() != NULL)
    {
        int result = hostFileNames()->checkMove(fromFile, toFile);
        if (result >= 0)
        {
            return result;
        }
    }
#endif
    // rename does not return an error if both files resolve to the same file
    // but we want to return an error in this case, to follow the behavior of mv
    if (samePaths(fromFile, toFile))
    {
        return EEXIST; // did not find a better error code to return
    }
    // for consistency with other platforms, we don't do the move if the target is
    // and existing file.
    if (fileExists(toFile))
    {
        return EEXIST;
    }

    if (rename(fromFile, toFile) == 0)
    {
        return 0; // move done
    }

    if (errno != EXDEV)
    {
        return errno; // move ko, no fallback
    }

    // Before trying the fallback copy+unlink, ensure that we can unlink fromFile.
    // If we can rename it in place, then we can unlink it.
    int errInfo;
    AutoFree fromFileNewname = temporaryFilename(fromFile, errInfo);
    if (errInfo != 0)
    {
        return errInfo;
    }

    if (rename(fromFile, fromFileNewname) == -1)
    {
        return errno;
    }
    // Good, here we know we can unlink fromFile, undo the rename
    if (rename(fromFileNewname, fromFile) == -1)
    {
        return errno; // should not happen, but...
    }

    // The files are on different file systems and the implementation does not support that.
    // Try to copy then unlink
    int copyStatus = copyFileDontDereferenceSymbolicLinks(fromFile, toFile, false, true, true); // 3rd arg=false : dont't force (good choice ?)
    if (copyStatus != 0)
    {
        return copyStatus; // fallback ko
    }
    // Note : no error returned if timestamps or mode not preserved

    // copy to is ok, now unlink from
    // in case of error, don't remove toFile, it's a bad idea !
    return unlink(fromFile);
}


/**
 * Locate the last directory delimiter in a file spec name
 *
 * @param name   The give name.
 *
 * @return The location of the last directory delimiter, or NULL if one is
 *         not found.
 */
const char* SysFileSystem::getPathEnd(const char *name)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->pathEnd(name);
    }
#endif
    return strrchr(name, PathDelimiter);             // find the last backslash in name
}


/**
 * Locate the last directory delimiter in a file spec name
 *
 * @param name   The give name.
 *
 * @return The location of the last directory delimiter, or NULL if one is
 *         not found.
 */
const char* SysFileSystem::getPathStart(const char *name)
{
#if defined(ORX_WASM)
    // after the host's drive
    if (hostFileNames() != NULL)
    {
        return hostFileNames()->pathStart(name);
    }
#endif
    // this always starts with the name
    return name;
}

/**
 * Retrieve the location where temporary files should be stored.
 * This will be the value of environment variable TMPDIR, if defined, or /tmp.
 *
 * @return true if successful, false otherwise.
 */
bool SysFileSystem::getTemporaryPath(FileNameBuffer &temporary)
{
#if defined(ORX_WASM)
    if (hostFileNames() != NULL && hostFileNames()->temporaryPath(temporary))
    {
        return true;
    }
#endif
    if (!SystemInterpreter::getEnvironmentVariable("TMPDIR", temporary))
    {
        temporary = "/tmp";
    }
    return true;
}



/**
 * Create a new SysFileIterator instance.
 *
 * @param path    The path we're going to be searching in
 * @param pattern The pattern to use. If NULL, then everything in the path will be returned.
 * @param buffer  A FileNameBuffer object used to construct the path name.
 */
SysFileIterator::SysFileIterator(const char *path, const char *pattern, FileNameBuffer &buffer, bool c)
{
    // save the pattern spec to check agains each path entry
    patternSpec = pattern;
    // and also save the directory we are searching in
    directory = path;

    // caseLess can be explicit or implicit, based on the characteristics of the path.
    // Mac file systems are generally case insensitive, but other unix variants are
    // usually case sensitive.
    caseLess = c || !SysFileSystem::isCaseSensitive(path);

#ifndef HAVE_FNM_CASEFOLD
    // if we're tasked with doing a caseless search but the option is
    // not available with fnmatch(), then we need to copy the pattern
    // spec and uppercase it.
    if (caseLess && patternSpec != NULL)
    {
        char *upperString = strdup(patternSpec);
        Utilities::strupper(upperString);
        patternSpec = upperString;
    }
#endif

    // this assumes we'll fail...if we find something,
    // we'll flip this
    completed = true;
    handle = opendir(path);
    // if didn't open, this either doesn't exist or
    // isn't a directory
    if (handle == NULL)
    {
        return;
    }
    // ok, we potentially have something to return
    completed = false;
    // go locate the first matching entry (if it can)
    findNextEntry();
}


/**
 * Destructor for the iteration operation.
 */
SysFileIterator::~SysFileIterator()
{
    close();
}


/**
 * close the iterator.
 */
void SysFileIterator::close()
{
    if (handle != 0)
    {
        closedir(handle);
        handle = 0;
    }
#ifndef HAVE_FNM_CASEFOLD
    // if we had to copy the patternSpec, make sure we free the copy up
    if (caseLess && patternSpec != NULL)
    {
        free((void *)patternSpec);
        patternSpec = NULL;
    }
#endif
}


/**
 * Check if the iterator has new results it can return.
 *
 * @return true if the iterator has another value to return, false if
 *         the iteration is complete.
 */
bool SysFileIterator::hasNext()
{
    return !completed;
}


/**
 * Retrieve the next iteration value.
 *
 * @param buffer     The buffer used to return the value.
 * @param attributes The returned system-dependent attributes of the next file.
 */
void SysFileIterator::next(FileNameBuffer &buffer, SysFileIterator::FileAttributes &attributes)
{
    if (completed)
    {
        buffer = "";
    }
    else
    {
        buffer = entry->d_name;
        attributes.findFileData = findFileData;
    }

    findNextEntry();
}


#if defined(ORX_WASM)
/**
 * stat64() for an entry of a directory.  On a host where a symbolic link is
 * an entry of its own, its time is the link's and its size 0, and it is a
 * directory if it names one, otherwise a file.
 */
static void getFileData(const char *name, struct stat64 *data)
{
    if (hostFileNames() != NULL && hostFileNames()->linksAreEntries())
    {
        struct stat64 link;
        if (lstat64(name, &link) == 0 && S_ISLNK(link.st_mode))
        {
            link.st_mode = (link.st_mode & ~S_IFMT) | (SysFileSystem::isDirectory(name) ? S_IFDIR : S_IFREG);
            link.st_size = 0;
            *data = link;
            return;
        }
    }
    stat64(name, data);
}
#else
#define getFileData stat64
#endif


/**
 * Scan forward through the directory to find the next matching entry.
 *
 * @return true if a matching entry was found, false for any error or nothign found.
 */
void SysFileIterator::findNextEntry()
{
    entry = readdir(handle);
    if (entry == NULL)
    {
        // we're done once we hit a failure
        completed = true;
        close();
        return;
    }

    // requesting everything? we've got what we want
    if (patternSpec == NULL)
    {
        // we need to perform the stat64() using the fully resolved name.
        // if there is an allocation error here, we have limited ability to raise
        // an error here so we will just fail silently and return incorrect information.
        // There is very low probability anybody will ever see this error.
        size_t bufferLength = strlen(directory) + strlen(entry->d_name) + 8;

        AutoFree fullName = (char *)malloc(bufferLength);
        if (fullName == (char *)NULL)
        {
            return;
        }
        snprintf(fullName, bufferLength, "%s/%s", directory, entry->d_name);

        // save the attribute information for this file
        getFileData(fullName, &findFileData);
        return;
    }

    int flags = FNM_NOESCAPE | FNM_PATHNAME;
    const char *testName = entry->d_name;

    // if this is a caseless search, there are two ways to
    // implement this. The easy way is to use the FNM_CASEFOLD
    // extension of fnmatch(). If this is not available, we need
    // to create an uppercase version of the name we're matching against
    // and compare against the already uppercased pattern.
    if (caseLess)
    {
#ifdef HAVE_FNM_CASEFOLD
        flags |= FNM_CASEFOLD;
#else
        char *upperName = strdup(testName);
        Utilities::strupper(upperName);
        testName = upperName;
#endif
    }

    // use fnmatch() to handle all of the globbing
    while (!matchesPattern(patternSpec, testName, flags))
    {
#ifndef HAVE_FNM_CASEFOLD
        // free the uppercase copy of the last test (only a caseless
        // search made one; otherwise testName is the readdir() entry)
        if (caseLess)
        {
            free((void *)testName);
        }
#endif
        entry = readdir(handle);
        if (entry == NULL)
        {
            // we're done once we hit a failure
            completed = true;
            close();
            return;
        }
        testName = entry->d_name;
#ifndef HAVE_FNM_CASEFOLD
        if (caseLess)
        {
            char *upperName = strdup(testName);
            Utilities::strupper(upperName);
            testName = upperName;
        }
#endif
    }
#ifndef HAVE_FNM_CASEFOLD
    // free the uppercase copy of the last test
    if (caseLess)
    {
        free((void *)testName);
    }
#endif
    // we need to perform the stat64() using the fully resolved name.
    // if there is an allocation error here, we have limited ability to raise
    // an error here so we will just fail silently and return incorrect information.
    // There is very low probability anybody will ever see this error.
    size_t bufferLength = strlen(directory) + strlen(entry->d_name) + 8;

    AutoFree fullName = (char *)malloc(bufferLength);
    if (fullName == (char *)NULL)
    {
        return;
    }
    snprintf(fullName, bufferLength, "%s/%s", directory, entry->d_name);

    // save the attribute information for this file
    getFileData(fullName, &findFileData);
    return;
}



