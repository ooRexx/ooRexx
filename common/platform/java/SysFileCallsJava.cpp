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
/*
 * File system calls that WASI preview 1 cannot express, or that Chicory's WASI
 * gets wrong, done by the Java launcher instead (import module "rexxjvm",
 * host/.../FileSys.java), over java.nio on the host's file system:
 *
 *   - stat/lstat: WASI's filestat has no mode, owner or group (st_mode came
 *     back with no permission bits), its times are unsigned (no date before
 *     1970), and Chicory 1.7.5 follows a relative symbolic link against the
 *     JVM's current directory instead of the link's (stat("/usr/bin/sh"),
 *     sh -> dash, failed).
 *   - fstat: no permission bits either (see orx_wasi_fstat).
 *   - access: WASI checks the capability rights of the preopened directory,
 *     not the file's permissions (every existing file was writable).
 *   - chmod: there is no chmod in WASI (setReadOnly did nothing).
 *   - rename: only the empty path (Chicory 1.7.5's path_rename asked Files.move
 *     for COPY_ATTRIBUTES, every rename failed; Endive's, since endive#276, works).
 *   - chdir: wasi-libc keeps the current directory as the string it was
 *     given, joined to the old one ("cd x/.." left "/d/x/.."): it is set to
 *     the host's real path instead, as a POSIX getcwd() returns it.
 *   - symlink: Chicory 1.7.5 takes the target for a path to resolve, and
 *     refuses an absolute one (EACCES): the target is stored as given.
 *   - utimes/utime: as for stat, no time before 1970.
 *   - open, read, write, lseek, close (wrapped at link time, -Wl,--wrap): a
 *     Windows device's name (NUL, CON...), which WASI cannot open (see below).
 *   - orxWasmOpen() (SysWasmHost.hpp): on a Windows host, a stream's file with
 *     the sharing mode Windows gives it natively (see below).
 *
 * Also, an empty path names nothing (ENOENT), as in POSIX; under WASI it was
 * the preopened directory itself.
 *
 * SysFileCallsJava.h redirects the interpreter's calls here (macros), but not this
 * file's own (ORX_WASI_FS_IMPLEMENTATION). The launcher's file system is the
 * host's (preopened at "/"), so a path in the module is the host's path.
 */

#include <errno.h>
#include <stdarg.h>
#include <strings.h>
#include <stdio.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/time.h>

extern "C"
{

#define RXJ_IMPORT(name) __attribute__((import_module("rexxjvm"), import_name(#name)))

RXJ_IMPORT(file_stat)
int rxj_file_stat(const char *path, int follow, int64_t *out);
RXJ_IMPORT(file_access)
int rxj_file_access(const char *path, int mode);
RXJ_IMPORT(file_chmod)
int rxj_file_chmod(const char *path, int mode);
RXJ_IMPORT(file_real_path)
int rxj_file_real_path(const char *path, char *buf, int size);
RXJ_IMPORT(file_real_name)
int rxj_file_real_name(const char *path, char *buf, int size);
RXJ_IMPORT(file_hidden)
int rxj_file_hidden(const char *path);
RXJ_IMPORT(file_attributes)
int rxj_file_attributes(const char *path);
RXJ_IMPORT(file_set_attributes)
int rxj_file_set_attributes(const char *path, int attributes);
RXJ_IMPORT(file_stored_name)
int rxj_file_stored_name(const char *path, char *buf, int size);
RXJ_IMPORT(file_case_sensitive)
int rxj_file_case_sensitive(const char *path);
RXJ_IMPORT(file_same)
int rxj_file_same(const char *path1, const char *path2);
RXJ_IMPORT(file_symlink)
int rxj_file_symlink(const char *target, const char *link);
RXJ_IMPORT(file_creation_time)
int rxj_file_creation_time(const char *path, int64_t *seconds);
RXJ_IMPORT(process_umask)
int rxj_process_umask(int launcher);
RXJ_IMPORT(stream_terminal)
int rxj_stream_terminal(int fd);
RXJ_IMPORT(file_set_times)
int rxj_file_set_times(const char *path, int flags, int64_t atime, int64_t mtime);

/* FileSys.java's error codes, mapped to this libc's errno values */
static int rxj_errno(int code)
{
    switch (code)
    {
        case 1:  return ENOENT;
        case 2:  return EACCES;
        case 3:  return EEXIST;
        case 4:  return ENOTDIR;
        case 5:  return EISDIR;
        case 6:  return ENOTEMPTY;
        case 7:  return EXDEV;
        case 8:  return ELOOP;
        case 9:  return EPERM;
        case 10: return EROFS;
        case 11: return EINVAL;
        case 12: return ENAMETOOLONG;
        case 13: return EBUSY;
        case 14: return ENOTSUP;
        case 16: return EBADF;
        default: return EIO;
    }
}

static int rxj_result(int code)
{
    if (code == 0)
    {
        return 0;
    }
    errno = rxj_errno(code);
    return -1;
}

/* ---- A Windows host: the interpreter's names and WASI's -----------------------

   On a JVM on Windows the interpreter has Windows names (C:\dir\file, either
   slash, C:file, \dir: platform/hosted's windowsHostFileNames(), which
   SysHostedJava.cpp gives it). WASI has no drives: the launcher preopens each one
   as a directory (/c, /d: Run.java, WinPath), and wasi-libc knows only those. The
   two meet here and nowhere else:

   - orx_wasi_name() makes a name of the interpreter's the one WASI knows. Every
     libc call that takes a name resolves it through __wasilibc_find_relpath_alloc(),
     which the build wraps (-Wl,--wrap) with the function below; the calls done by
     the launcher instead (stat, access...) come through rxj_path().
   - orx_wasi_name_back() makes a name libc gives (getcwd) or the launcher gives
     (the real path) the interpreter's.

   On any other host both leave a name as it is. */

RXJ_IMPORT(host_windows)
int rxj_host_windows(void);

int orx_wasi_windows(void)
{
    static int windows = -1;
    if (windows < 0)
    {
        windows = rxj_host_windows() ? 1 : 0;
    }
    return windows;
}

static int rxj_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int rxj_slash(char c)
{
    return c == '/' || c == '\\';
}

/* the drive of WASI's current directory (/c/...), in lower case; 0 if it has none */
static char rxj_current_drive(void)
{
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) != NULL && cwd[0] == '/' && rxj_letter(cwd[1]) && (cwd[2] == '/' || cwd[2] == '\0'))
    {
        return cwd[1];
    }
    return 0;
}

/* name as WASI knows it: name itself, or its translation in buf */
const char *orx_wasi_name(const char *name, char *buf, size_t size)
{
    if (name == NULL || *name == '\0' || !orx_wasi_windows() || strlen(name) + 4 > size)
    {
        return name;
    }
    const char *rest = name;
    char *out = buf;
    /* Win32's namespace prefixes: \\?\C:\dir and \\.\C:\dir are C:\dir, \\?\UNC\server\share
       is \\server\share (java.nio takes long names without them: SysFileTree's
       TEST_LONG_PATHS_WINDOWSONLY, tests/windows/sockattr.rex); \\.\NUL and the like stay
       as they are */
    if (rxj_slash(name[0]) && rxj_slash(name[1]) && (name[2] == '?' || name[2] == '.') && rxj_slash(name[3]))
    {
        const char *n = name + 4;
        if (rxj_letter(n[0]) && n[1] == ':' && (rxj_slash(n[2]) || n[2] == '\0'))
        {
            name = rest = n;
        }
        else if (name[2] == '?' && strncasecmp(n, "UNC", 3) == 0 && rxj_slash(n[3]))
        {
            *out++ = '/';
            *out++ = '/';
            rest = n + 4;
            name = "";                        /* skips the drive's cases below */
        }
    }
    if (rxj_letter(name[0]) && name[1] == ':')
    {
        char drive = name[0] >= 'A' && name[0] <= 'Z' ? name[0] + ('a' - 'A') : name[0];
        rest = name + 2;
        if (rxj_slash(*rest))                 /* C:\dir: /c/dir */
        {
            *out++ = '/';
            *out++ = drive;
        }
        else if (drive == rxj_current_drive())  /* C:file on the current drive: file */
        {
            if (*rest == '\0')
            {
                rest = ".";
            }
        }
        else                                  /* C:file on another: from its root */
        {
            *out++ = '/';
            *out++ = drive;
            *out++ = '/';
        }
    }
    else if (rxj_slash(name[0]) && !rxj_slash(name[1]))   /* \dir: the current drive's */
    {
        char drive = rxj_current_drive();
        if (drive != 0)
        {
            *out++ = '/';
            *out++ = drive;
        }
    }
    /* else relative, or \\server\share (as it is: //server/share) */
    for (; *rest != '\0'; rest++)
    {
        *out++ = *rest == '\\' ? '/' : *rest;
    }
    *out = '\0';
    return buf;
}

/* a name of WASI's (/c/dir) made the interpreter's (C:\dir), in place; it may grow
   by one character (/c is C:\) */
void orx_wasi_name_back(char *name)
{
    if (!orx_wasi_windows())
    {
        return;
    }
    if (name[0] == '/' && rxj_letter(name[1]) && (name[2] == '/' || name[2] == '\0'))
    {
        int root = name[2] == '\0';
        name[0] = name[1] >= 'a' && name[1] <= 'z' ? name[1] - ('a' - 'A') : name[1];
        name[1] = ':';
        if (root)
        {
            name[2] = '\\';
            name[3] = '\0';
        }
    }
    for (; *name != '\0'; name++)
    {
        if (*name == '/')
        {
            *name = '\\';
        }
    }
}

/* set while this file gives libc a name that is WASI's already (chdir) */
static _Thread_local int rxj_wasi_name = 0;

/* wasi-libc's resolution of every name it is given (see above) */
int __real___wasilibc_find_relpath_alloc(const char *path, const char **abs_prefix, char **relative_buf,
                                         size_t *relative_buf_len, int can_realloc);
int __wrap___wasilibc_find_relpath_alloc(const char *path, const char **abs_prefix, char **relative_buf,
                                         size_t *relative_buf_len, int can_realloc)
{
    char buf[PATH_MAX];
    if (!rxj_wasi_name)
    {
        path = orx_wasi_name(path, buf, sizeof(buf));
    }
    return __real___wasilibc_find_relpath_alloc(path, abs_prefix, relative_buf, relative_buf_len, can_realloc);
}

/* The absolute path of p as WASI knows it (relative to WASI's current directory), in
   buf; NULL, with errno set, if there is none */
static const char *rxj_path(const char *p, char *buf, size_t size)
{
    char name[PATH_MAX];
    if (p == NULL)
    {
        errno = EFAULT;
        return NULL;
    }
    if (*p == '\0')
    {
        errno = ENOENT;
        return NULL;
    }
    if (orx_wasi_windows())
    {
        p = orx_wasi_name(p, name, sizeof(name));
        if (*p == '/')
        {
            if (strlen(p) + 1 > size)
            {
                errno = ENAMETOOLONG;
                return NULL;
            }
            return strcpy(buf, p);
        }
    }
    if (*p == '/')
    {
        return p;
    }
    if (getcwd(buf, size) == NULL)
    {
        return NULL;
    }
    size_t l = strlen(buf);
    if (l + 1 + strlen(p) + 1 > size)
    {
        errno = ENAMETOOLONG;
        return NULL;
    }
    if (l == 0 || buf[l - 1] != '/')
    {
        buf[l++] = '/';
    }
    strcpy(buf + l, p);
    return buf;
}

/* ---- A Windows host: device names (NUL, CON, COM1...) --------------------------

   Windows takes NUL, CON, AUX, PRN, COM1 to COM9, LPT1 to LPT9, CONIN$ and CONOUT$
   as the last name of a path, in any case, with a colon, periods or spaces at its
   end, for the device (platform/hosted's deviceName() makes such a name the
   device's: qualify('dir\nul:') is NUL). java.nio opens the device with any such
   path (FileChannel.open of NUL, of D:\dir\NUL, writes and reads at its end), but
   its attributes fail ("The parameter is incorrect"; tests/probe/devices), and
   Endive's path_open asks for them first (lstat of the last name) and gives EIO.
   So a device never goes to WASI: open() gives a descriptor of this file's own,
   above WASI's (RXJ_DEV_BASE), whose reads, writes and close go to the launcher
   (FileSys.java's dev_*: a FileChannel of the device's bare name); lseek is 0, as
   Windows gives it for a device; fstat says a character device (SysFile then
   takes it as transient, as natively). stat and access by name say that it
   exists and is a file, as native ooRexx does (GetFileAttributes). Not after
   \\server\share, \\?\ or \\.\, as in deviceName(). Every name goes through
   here only on a Windows host. */

RXJ_IMPORT(dev_open)
int rxj_dev_open(const char *name, int read, int write);
RXJ_IMPORT(dev_read)
int rxj_dev_read(int handle, void *buf, int len);
RXJ_IMPORT(dev_write)
int rxj_dev_write(int handle, const void *buf, int len);
RXJ_IMPORT(dev_close)
int rxj_dev_close(int handle);
RXJ_IMPORT(file_open)
int rxj_file_open(const char *path, int flags, int share);
RXJ_IMPORT(file_seek)
int64_t rxj_file_seek(int handle, int64_t offset, int whence);
RXJ_IMPORT(file_fstat)
int rxj_file_fstat(int handle, int64_t *out);

#define RXJ_DEV_BASE 0x30000000
#define RXJ_DEV_MAX 64

/* the launcher's handle of each descriptor of this file's own (+1: 0 is a free
   slot), the access mode it was opened with, and whether it is a file
   (orxWasmOpen()) and not a device */
static int rxj_devs[RXJ_DEV_MAX];
static int rxj_dev_modes[RXJ_DEV_MAX];
static int rxj_dev_files[RXJ_DEV_MAX];

/* the length of name's device, the start of whose last name is in *last; 0 if
   name is no device */
static size_t rxj_device(const char *name, const char **last)
{
    if (name == NULL || !orx_wasi_windows() || (rxj_slash(name[0]) && rxj_slash(name[1])))
    {
        return 0;
    }
    const char *l = name;
    for (const char *c = name; *c != '\0'; c++)
    {
        if (rxj_slash(*c))
        {
            l = c + 1;
        }
    }
    size_t length = strlen(l);
    if (length > 0 && l[length - 1] == ':')
    {
        length--;
    }
    while (length > 0 && (l[length - 1] == '.' || l[length - 1] == ' '))
    {
        length--;
    }
    static const char *devices[] = { "NUL", "CON", "AUX", "PRN", "CONIN$", "CONOUT$", NULL };
    int device = 0;
    for (const char **d = devices; *d != NULL && !device; d++)
    {
        device = length == strlen(*d) && strncasecmp(l, *d, length) == 0;
    }
    if (!device && length == 4 && (strncasecmp(l, "COM", 3) == 0 || strncasecmp(l, "LPT", 3) == 0))
    {
        device = l[3] >= '1' && l[3] <= '9';
    }
    *last = l;
    return device ? length : 0;
}

/* the slot of a device descriptor, or -1 */
static int rxj_dev_slot(int fd)
{
    int slot = fd - RXJ_DEV_BASE;
    return slot >= 0 && slot < RXJ_DEV_MAX && rxj_devs[slot] != 0 ? slot : -1;
}

/* a descriptor of this file's own for the launcher's handle; -1 (EMFILE), with the
   handle closed, if there is no free slot */
static int rxj_dev_descriptor(int handle, int access, int file)
{
    for (int slot = 0; slot < RXJ_DEV_MAX; slot++)
    {
        if (__sync_bool_compare_and_swap(&rxj_devs[slot], 0, handle + 1))
        {
            rxj_dev_modes[slot] = access;
            rxj_dev_files[slot] = file;
            return RXJ_DEV_BASE + slot;
        }
    }
    rxj_dev_close(handle);
    errno = EMFILE;
    return -1;
}

/* The permissions of what the program creates. WASI takes none: the launcher creates a
   file with 0666 and a directory with 0777, less its own umask. That is not enough if
   the program asks for other ones (SysMkDir's mode), has changed its umask, or runs in
   a warm JVM, whose umask is not the program's: they are set then, once created. */
static bool rxj_usual_mode(mode_t mode, mode_t usual)
{
    static int launcher = -2;
    if (orx_wasi_windows())
    {
        return true;                   /* no permissions there */
    }
    if (launcher == -2)
    {
        launcher = rxj_process_umask(1);
    }
    /* not told: it is taken for the program's */
    mode_t mask = orx_wasi_current_umask();
    mode_t its = launcher == -1 ? mask : (mode_t)launcher;
    return (mode & 0777 & ~mask) == (usual & ~its);
}

static void rxj_set_new_mode(const char *path, mode_t mode)
{
    int e = errno;
    orx_wasi_chmod(path, mode & 0777 & ~orx_wasi_current_umask());
    errno = e;
}

/* WASI has no file type for a FIFO, a socket or a device: Endive's fstat gives
   them UNKNOWN (st_mode 0; tests/probe/fifo), so SysFile took a FIFO for a file
   of size 0, not for a transient stream (CHARS and LINES gave 0: bug #2223's
   tests, r13991), and /dev/null for a file, not for a device. open() asks the
   launcher's stat for such a file's type, by its name, and orx_wasi_fstat
   gives it; close() forgets it */
#define RXJ_TYPES_MAX 1024
static mode_t rxj_types[RXJ_TYPES_MAX];
static int rxj_stat(const char *p, struct stat *st, int follow);

static int rxj_in_use(int rc, const char *path);
int __real_open(const char *path, int flags, ...);
static int rxj_open(const char *path, int flags, mode_t mode)
{
    int fd = __real_open(path, flags, mode);
    int error = errno;
    if (fd >= 0 && fd < RXJ_TYPES_MAX)
    {
        int e = errno;
        struct stat st;
        rxj_types[fd] = 0;
        if (fstat(fd, &st) == 0 && (st.st_mode & S_IFMT) == 0 && rxj_stat(path, &st, 1) == 0)
        {
            rxj_types[fd] = st.st_mode & S_IFMT;
        }
        errno = e;
    }
    struct stat target;
    if (fd < 0 && errno == EIO && orx_wasi_windows() && (flags & O_ACCMODE) != O_RDONLY &&
        rxj_stat(path, &target, 1) == 0 && (target.st_mode & S_IWUSR) == 0)
    {
        /* a read-only file, not one in use: what a link names, as open() (access()
           is for the link itself) */
        errno = EACCES;
        return fd;
    }
    if (fd < 0)
    {
        errno = error;
    }
    return rxj_in_use(fd, path);
}

int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0)
    {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    const char *last;
    size_t length = rxj_device(path, &last);
    if (length == 0)
    {
        bool creates = (flags & O_CREAT) != 0 && !rxj_usual_mode(mode, 0666) && orx_wasi_access(path, F_OK) != 0;
        int fd = rxj_open(path, flags, mode);
        if (fd >= 0 && creates)
        {
            rxj_set_new_mode(path, mode);
        }
        return fd;
    }
    char name[8];
    memcpy(name, last, length);
    name[length] = '\0';
    int access = flags & O_ACCMODE;
    int handle = rxj_dev_open(name, access != O_WRONLY, access != O_RDONLY);
    if (handle < 0)
    {
        return rxj_result(-handle);
    }
    return rxj_dev_descriptor(handle, access, 0);
}

ssize_t __real_read(int fd, void *buf, size_t len);
ssize_t __wrap_read(int fd, void *buf, size_t len)
{
    int slot = rxj_dev_slot(fd);
    if (slot < 0)
    {
        return __real_read(fd, buf, len);
    }
    int n = rxj_dev_read(rxj_devs[slot] - 1, buf, len > INT_MAX ? INT_MAX : (int)len);
    return n < 0 ? rxj_result(-n) : n;
}

ssize_t __real_write(int fd, const void *buf, size_t len);
ssize_t __wrap_write(int fd, const void *buf, size_t len)
{
    int slot = rxj_dev_slot(fd);
    if (slot < 0)
    {
        return __real_write(fd, buf, len);
    }
    int n = rxj_dev_write(rxj_devs[slot] - 1, buf, len > INT_MAX ? INT_MAX : (int)len);
    return n < 0 ? rxj_result(-n) : n;
}

off_t __real_lseek(int fd, off_t offset, int whence);
off_t __wrap_lseek(int fd, off_t offset, int whence)
{
    int slot = rxj_dev_slot(fd);
    if (slot < 0)
    {
        return __real_lseek(fd, offset, whence);
    }
    if (!rxj_dev_files[slot])          /* a device: always at 0 */
    {
        return 0;
    }
    int w = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? 1 : whence == SEEK_END ? 2 : -1;
    if (w < 0)
    {
        errno = EINVAL;
        return -1;
    }
    int64_t position = rxj_file_seek(rxj_devs[slot] - 1, (int64_t)offset, w);
    return position < 0 ? rxj_result((int)-position) : (off_t)position;
}

int __real_close(int fd);
int __wrap_close(int fd)
{
    int slot = rxj_dev_slot(fd);
    if (slot < 0)
    {
        if (fd >= 0 && fd < RXJ_TYPES_MAX)
        {
            rxj_types[fd] = 0;
        }
        return __real_close(fd);
    }
    int handle = rxj_devs[slot] - 1;
    rxj_devs[slot] = 0;
    return rxj_result(rxj_dev_close(handle));
}

/* out[], as FileSys.fileStat writes it */
enum { F_TYPE, F_MODE, F_UID, F_GID, F_SIZE, F_ATIME, F_MTIME, F_CTIME, F_INO, F_DEV, F_NLINK, F_RDEV, F_COUNT };

static void rxj_timespec(struct timespec *ts, int64_t ns)
{
    int64_t s = ns / 1000000000;
    int64_t r = ns % 1000000000;
    if (r < 0)
    {
        s--;
        r += 1000000000;
    }
    ts->tv_sec = (time_t)s;
    ts->tv_nsec = (long)r;
}

/* A path that ends with a separator names a directory: "file/" is ENOTDIR, as in
   POSIX (the launcher's java.nio paths drop the separator) */
static int rxj_names_directory(const char *path)
{
    size_t l = strlen(path);
    return l > 1 && path[l - 1] == '/';
}

static void rxj_fill_stat(struct stat *st, const int64_t *f);

static int rxj_stat(const char *p, struct stat *st, int follow)
{
    char buf[PATH_MAX];
    const char *last;
    if (rxj_device(p, &last) != 0)     /* a device: a file that exists, as natively */
    {
        memset(st, 0, sizeof(*st));
        st->st_mode = S_IFREG | 0666;
        st->st_nlink = 1;
        st->st_blksize = 4096;
        return 0;
    }
    const char *path = rxj_path(p, buf, sizeof(buf));
    if (path == NULL)
    {
        return -1;
    }
    int64_t f[F_COUNT];
    /* with the separator, a symbolic link is followed even by lstat */
    int rc = rxj_file_stat(path, follow || rxj_names_directory(path), f);
    if (rc != 0)
    {
        return rxj_result(rc);
    }
    if (rxj_names_directory(path) && f[F_TYPE] != 2)
    {
        errno = ENOTDIR;
        return -1;
    }
    rxj_fill_stat(st, f);
    return 0;
}

/* st from the launcher's out[] */
static void rxj_fill_stat(struct stat *st, const int64_t *f)
{
    static const mode_t types[] = { 0, S_IFREG, S_IFDIR, S_IFLNK, S_IFCHR, S_IFBLK, S_IFIFO, S_IFSOCK };
    memset(st, 0, sizeof(*st));
    st->st_mode = (f[F_TYPE] >= 0 && f[F_TYPE] < 8 ? types[f[F_TYPE]] : 0) | (mode_t)(f[F_MODE] & 07777);
    st->st_uid = (uid_t)f[F_UID];
    st->st_gid = (gid_t)f[F_GID];
    st->st_size = (off_t)f[F_SIZE];
    st->st_ino = (ino_t)f[F_INO];
    st->st_dev = (dev_t)f[F_DEV];
    st->st_rdev = (dev_t)f[F_RDEV];
    st->st_nlink = (nlink_t)f[F_NLINK];
    st->st_blksize = 4096;
    st->st_blocks = (blkcnt_t)((f[F_SIZE] + 511) / 512);
    rxj_timespec(&st->st_atim, f[F_ATIME]);
    rxj_timespec(&st->st_mtim, f[F_MTIME]);
    rxj_timespec(&st->st_ctim, f[F_CTIME]);
}

int orx_wasi_stat(const char *p, struct stat *st)
{
    return rxj_stat(p, st, 1);
}

int orx_wasi_lstat(const char *p, struct stat *st)
{
    return rxj_stat(p, st, 0);
}

/* fstat has a descriptor, not a path: WASI's fstat (type, size, times), with
   permission bits for what the descriptor was opened for (SysFile reads them
   to decide whether a stream is readable and writable) */
int orx_wasi_fstat(int fd, struct stat *st)
{
    int slot = rxj_dev_slot(fd);
    if (slot >= 0 && rxj_dev_files[slot])  /* a file of orxWasmOpen()'s: the file's own, */
    {                                      /* with the bits of its access mode, as below */
        int64_t f[F_COUNT];
        int rc = rxj_file_fstat(rxj_devs[slot] - 1, f);
        if (rc != 0)
        {
            return rxj_result(rc);
        }
        rxj_fill_stat(st, f);
        if (f[F_TYPE] == 6)            /* a named pipe (\\.\pipe\name): its type alone,     */
        {                              /* with no permissions, as Windows' C library gives  */
            st->st_mode = S_IFIFO;     /* it: TRANSIENT, not readable, so LINES and CHARS   */
                                       /* are 0, as natively                                */
            return 0;
        }
        int m = rxj_dev_modes[slot];
        st->st_mode = S_IFREG | (m == O_RDONLY ? 0444 : m == O_WRONLY ? 0200 : 0644);
        return 0;
    }
    if (slot >= 0)                     /* a device: a character device */
    {
        memset(st, 0, sizeof(*st));
        st->st_mode = S_IFCHR | (rxj_dev_modes[slot] == O_RDONLY ? 0444 : rxj_dev_modes[slot] == O_WRONLY ? 0222 : 0666);
        st->st_nlink = 1;
        st->st_blksize = 4096;
        return 0;
    }
    int rc = fstat(fd, st);
    if (rc == 0 && (st->st_mode & S_IFMT) == 0 && fd >= 0 && fd < RXJ_TYPES_MAX)
    {
        st->st_mode |= rxj_types[fd];  /* a FIFO, a socket, a device: open()'s */
    }
    if (rc != 0 || (st->st_mode & 07777) != 0)
    {
        return rc;
    }
    if (S_ISDIR(st->st_mode))
    {
        st->st_mode |= 0755;
        return 0;
    }
    int fl = fcntl(fd, F_GETFL);
    if (fl == -1)
    {
        return 0;
    }
    switch (fl & O_ACCMODE)
    {
        case O_RDONLY: st->st_mode |= 0444; break;
        case O_WRONLY: st->st_mode |= 0200; break;
        default:       st->st_mode |= 0644; break;
    }
    return 0;
}

int orx_wasi_access(const char *p, int mode)
{
    char buf[PATH_MAX];
    const char *last;
    if (rxj_device(p, &last) != 0)     /* a device: readable and writable */
    {
        return (mode & X_OK) != 0 ? (errno = EACCES, -1) : 0;
    }
    const char *path = rxj_path(p, buf, sizeof(buf));
    if (path == NULL)
    {
        return -1;
    }
    if (rxj_names_directory(path))
    {
        struct stat st;
        if (rxj_stat(p, &st, 1) != 0)     /* p, not path: rxj_stat() resolves it itself */
        {
            return -1;
        }
    }
    return rxj_result(rxj_file_access(path, mode & (R_OK | W_OK | X_OK)));
}

int orx_wasi_chmod(const char *p, mode_t mode)
{
    char buf[PATH_MAX];
    const char *path = rxj_path(p, buf, sizeof(buf));
    return path == NULL ? -1 : rxj_result(rxj_file_chmod(path, (int)(mode & 07777)));
}

/* A Windows host does not remove, rename or open a file that is open without sharing that
   (a stream's: file_open), with an error of the system's that WASI has no name for and
   gives as EIO; it is a sharing violation, EBUSY here (HostFileNames::systemError()) */
static int rxj_in_use(int rc, const char *path)
{
    if (rc < 0 && errno == EIO && orx_wasi_windows())
    {
        errno = orx_wasi_access(path, F_OK) == 0 ? EBUSY : EIO;
    }
    return rc;
}

int orx_wasi_rename(const char *from, const char *to)
{
    // Endive's own path_rename since endive#276 (Chicory 1.7.5's asked Files.move for
    // COPY_ATTRIBUTES: every rename failed); only the empty path stays ours: wasi-libc
    // makes it ".", so rename("", "") succeeded
    if (*from == '\0' || *to == '\0')
    {
        errno = ENOENT;
        return -1;
    }
    return rxj_in_use(rename(from, to), from);
}

/* flags: 1 set the access time, 2 set the modification time */
static int rxj_times(const char *p, int flags, int64_t atime, int64_t mtime)
{
    char buf[PATH_MAX];
    const char *path = rxj_path(p, buf, sizeof(buf));
    return path == NULL ? -1 : rxj_result(rxj_file_set_times(path, flags, atime, mtime));
}

static int64_t rxj_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

int orx_wasi_utimes(const char *p, const struct timeval tv[2])
{
    if (tv == NULL)
    {
        int64_t now = rxj_now();
        return rxj_times(p, 3, now, now);
    }
    return rxj_times(p, 3, (int64_t)tv[0].tv_sec * 1000000000 + (int64_t)tv[0].tv_usec * 1000,
                           (int64_t)tv[1].tv_sec * 1000000000 + (int64_t)tv[1].tv_usec * 1000);
}

int orx_wasi_utime(const char *p, const struct utimbuf *t)
{
    if (t == NULL)
    {
        int64_t now = rxj_now();
        return rxj_times(p, 3, now, now);
    }
    return rxj_times(p, 3, (int64_t)t->actime * 1000000000, (int64_t)t->modtime * 1000000000);
}

/* chdir() to a name that is WASI's already (/c/dir): libc resolves it like any other */
int orx_wasi_chdir_wasi(const char *path)
{
    rxj_wasi_name++;
    int rc = chdir(path);
    rxj_wasi_name--;
    return rc;
}

int orx_wasi_chdir(const char *p)
{
    char buf[PATH_MAX], real[PATH_MAX];
    const char *path = rxj_path(p, buf, sizeof(buf));
    if (path == NULL)
    {
        return -1;
    }
    int rc = rxj_file_real_path(path, real, sizeof(real));
    if (rc != 0)
    {
        return rxj_result(rc);
    }
    return orx_wasi_chdir_wasi(real);
}

/* getcwd(), the interpreter's name for it */
char *orx_wasi_getcwd(char *buf, size_t size)
{
    if (!orx_wasi_windows())
    {
        return getcwd(buf, size);
    }
    char name[PATH_MAX + 2];
    if (getcwd(name, PATH_MAX) == NULL)
    {
        return NULL;
    }
    orx_wasi_name_back(name);
    size_t length = strlen(name) + 1;
    if (buf == NULL)
    {
        buf = static_cast<char *>(malloc(size > length ? size : length));
        if (buf == NULL)
        {
            return NULL;
        }
    }
    else if (size < length)
    {
        errno = ERANGE;
        return NULL;
    }
    memcpy(buf, name, length);
    return buf;
}

/* realpath(): on a Windows host the launcher's, in the interpreter's form */
char *orx_wasi_realpath(const char *p, char *resolved)
{
    if (!orx_wasi_windows())
    {
        return realpath(p, resolved);
    }
    char buf[PATH_MAX], real[PATH_MAX + 2];
    const char *path = rxj_path(p, buf, sizeof(buf));
    if (path == NULL)
    {
        return NULL;
    }
    int rc = rxj_file_real_name(path, real, PATH_MAX);
    if (rc != 0)
    {
        errno = rxj_errno(rc);
        return NULL;
    }
    orx_wasi_name_back(real);
    return resolved != NULL ? strcpy(resolved, real) : strdup(real);
}

/* SysWasmHost.hpp's orxWasmFileHidden(), for a Windows host: the file's hidden
   attribute, 1 or 0; -1 elsewhere, or when the launcher cannot tell */
int orxWasmFileHidden(const char *name)
{
    char buf[PATH_MAX];
    if (!orx_wasi_windows())
    {
        return -1;
    }
    const char *path = rxj_path(name, buf, sizeof(buf));
    return path == NULL ? -1 : rxj_file_hidden(path);
}

/* SysWasmHost.hpp's orxWasmFileCreationTime(), for a Windows host */
int orxWasmFileCreationTime(const char *name, long long *seconds)
{
    char buf[PATH_MAX];
    int64_t time;
    if (!orx_wasi_windows())
    {
        return 0;
    }
    const char *path = rxj_path(name, buf, sizeof(buf));
    if (path == NULL || rxj_file_creation_time(path, &time) != 1)
    {
        return 0;
    }
    *seconds = (long long)time;
    return 1;
}

/* mkdir() with its mode, which WASI does not take */
int orx_wasi_mkdir(const char *path, mode_t mode)
{
    if (mkdir(path, mode) != 0)
    {
        return -1;
    }
    if (!rxj_usual_mode(mode, 0777))
    {
        rxj_set_new_mode(path, mode);
    }
    return 0;
}

int orx_wasi_unlink(const char *path)
{
    return rxj_in_use(unlink(path), path);
}

/* Windows does not remove the current directory of a process either. The JVM's is not
   the program's, so the system does not know it */
int orx_wasi_rmdir(const char *path)
{
    char current[PATH_MAX + 2], name[PATH_MAX + 2];
    struct stat st;
    if (orx_wasi_windows() && orx_wasi_lstat(path, &st) == 0 && S_ISDIR(st.st_mode) &&
        orx_wasi_getcwd(current, sizeof(current)) != NULL &&
        orx_wasi_realpath(path, name) != NULL && strcasecmp(current, name) == 0)
    {
        errno = EBUSY;
        return -1;
    }
    return rxj_in_use(rmdir(path), path);
}

/* isatty(): the launcher tells for the standard streams (1, 0), or not (-1) */
int orx_wasi_isatty(int fd)
{
    int terminal = fd >= 0 && fd <= 2 ? rxj_stream_terminal(fd) : -1;
    if (terminal == 0)
    {
        errno = ENOTTY;
    }
    return terminal >= 0 ? terminal : isatty(fd);
}

/* SysWasmHost.hpp's orxWasmFileAttributes(), for a Windows host: the file's
   archive, hidden, read-only and system attributes (ORX_WASM_ATTRIBUTE_*, the
   launcher's bits are the same), -1 elsewhere or when the launcher cannot tell.
   Nothing is remembered between calls, so a NULL name has nothing to forget */
int orxWasmFileAttributes(const char *name)
{
    char buf[PATH_MAX];
    if (name == NULL || !orx_wasi_windows())
    {
        return -1;
    }
    const char *path = rxj_path(name, buf, sizeof(buf));
    return path == NULL ? -1 : rxj_file_attributes(path);
}

/* orxWasmSetFileAttributes(): 1 set, 0 not, -1 elsewhere (no such attributes) */
int orxWasmSetFileAttributes(const char *name, int attributes)
{
    char buf[PATH_MAX];
    if (!orx_wasi_windows())
    {
        return -1;
    }
    const char *path = rxj_path(name, buf, sizeof(buf));
    return path == NULL ? 0 : rxj_file_set_attributes(path, attributes);
}

/* SysWasmHost.hpp's orxWasmStoredName(), for a Windows host: the last name of an
   existing file as the file system stores it (the long name of an 8.3 name), without
   its directory, 1; 0 elsewhere, or when the launcher cannot tell or it does not fit */
int orxWasmStoredName(const char *name, char *buf, int size)
{
    char p[PATH_MAX];
    if (!orx_wasi_windows() || buf == NULL || size <= 0)
    {
        return 0;
    }
    const char *path = rxj_path(name, p, sizeof(p));
    return path != NULL && rxj_file_stored_name(path, buf, size) == 0 ? 1 : 0;
}

/* SysWasmHost.hpp's orxWasmCaseSensitive(), for a Windows host: whether the directory
   of a name (or the nearest one above it that exists) tells names apart by case; 1, 0,
   or -1 when the launcher cannot tell, and always elsewhere */
int orxWasmCaseSensitive(const char *name)
{
    char p[PATH_MAX];
    if (!orx_wasi_windows())
    {
        return -1;
    }
    const char *path = rxj_path(name, p, sizeof(p));
    return path == NULL ? -1 : rxj_file_case_sensitive(path);
}

/* SysWasmHost.hpp's orxWasmSameFile(), for a Windows host: whether two names are the
   same existing file (the volume and the file's identifier); 1, 0 (or one does not
   exist), or -1 when the launcher cannot tell, and always elsewhere */
int orxWasmSameFile(const char *name1, const char *name2)
{
    char p1[PATH_MAX], p2[PATH_MAX];
    if (!orx_wasi_windows())
    {
        return -1;
    }
    const char *path1 = rxj_path(name1, p1, sizeof(p1));
    const char *path2 = rxj_path(name2, p2, sizeof(p2));
    return path1 == NULL || path2 == NULL ? -1 : rxj_file_same(path1, path2);
}

int orx_wasi_symlink(const char *target, const char *link)
{
    char buf[PATH_MAX];
    if (target == NULL || *target == '\0')
    {
        errno = ENOENT;
        return -1;
    }
    const char *path = rxj_path(link, buf, sizeof(buf));
    return path == NULL ? -1 : rxj_result(rxj_file_symlink(target, path));
}

/* ---- A Windows host: the sharing modes of a stream ----------------------------

   Native Windows opens a stream's file with a sharing mode (_sopen(): an explicit
   OPEN denies reading and writing to others unless SHARED, SHAREREAD or
   SHAREWRITE; an implicit open denies writing), so that a second open that the
   first one does not allow fails (EACCES, ERROR:13). WASI has no sharing modes.
   SysWasmHost.hpp's orxWasmOpen() (main r13982) gives them to the host: here the
   launcher opens the file (FileSys.java's file_open: java.nio with
   ExtendedOpenOption.NOSHARE_READ and NOSHARE_WRITE, which follow Win32's rules,
   tests/probe/sharing) and the file becomes a descriptor of this file's own, as a
   device does, whose read, write, lseek, fstat and close go to the launcher.

   Only on a Windows host: any other host takes libc's open() (-2), and so do
   devices (__wrap_open above) and a name that ends with a separator. RX_SH_DENYNO (SHARED) comes here too, denying
   nothing: through WASI, Windows refused the open just the same, but Endive gave
   the violation as EIO (ERROR:5, where native ooRexx says ERROR:13;
   results/sharing). SysFile seeks to the end itself for O_APPEND, which the
   launcher therefore does not ask for. */

/* SysFile.hpp's RX_SH_* under ORX_WASM: Windows' _SH_* */
#define RXJ_SH_DENYRW 0x10
#define RXJ_SH_DENYWR 0x20
#define RXJ_SH_DENYRD 0x30
#define RXJ_SH_DENYNO 0x40

/* file_open's flags and sharing */
enum { RXJ_O_READ = 1, RXJ_O_WRITE = 2, RXJ_O_CREAT = 4, RXJ_O_EXCL = 8, RXJ_O_TRUNC = 16 };
enum { RXJ_NOSHARE_READ = 1, RXJ_NOSHARE_WRITE = 2 };

int orxWasmOpen(const char *name, int flags, int mode, int share)
{
    (void)mode;                        /* as WASI's open: no attributes on Windows */
    const char *last;
    if (!orx_wasi_windows() || rxj_device(name, &last) != 0)
    {
        return -2;
    }
    char buf[PATH_MAX];
    const char *path = rxj_path(name, buf, sizeof(buf));
    if (path == NULL)
    {
        return -1;
    }
    /* "file\" names a directory, which WASI refuses (ENOTDIR, ENOENT); java.nio would
       drop the separator and open the file (Stream's test_bug_1940) */
    if (rxj_names_directory(path))
    {
        return -2;
    }
    int access = flags & O_ACCMODE;
    int f = (access != O_WRONLY ? RXJ_O_READ : 0) | (access != O_RDONLY ? RXJ_O_WRITE : 0)
          | ((flags & O_CREAT) != 0 ? RXJ_O_CREAT : 0) | ((flags & O_EXCL) != 0 ? RXJ_O_EXCL : 0)
          | ((flags & O_TRUNC) != 0 ? RXJ_O_TRUNC : 0);
    int s = share == RXJ_SH_DENYRW ? RXJ_NOSHARE_READ | RXJ_NOSHARE_WRITE
          : share == RXJ_SH_DENYWR ? RXJ_NOSHARE_WRITE
          : share == RXJ_SH_DENYRD ? RXJ_NOSHARE_READ : 0;
    int handle = rxj_file_open(path, f, s);
    if (handle < 0)
    {
        return rxj_result(-handle);
    }
    return rxj_dev_descriptor(handle, access, 1);
}

} // extern "C"
