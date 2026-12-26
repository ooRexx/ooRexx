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
/* WASI compatibility: the functions of SysWasiCompat.h that are not inline.
   The weak ones are this build's answer when the host has none; a host that
   has one defines it (strong), and the linker takes the host's.  They are
   libc's or C's names: C linkage. */
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <netdb.h>
#include <pwd.h>
#include "SysWasmHost.hpp"

extern "C"
{

/* no processes in WASI preview 1 */
pid_t fork(void) { errno = ENOSYS; return -1; }

/* no shell in WASI preview 1 */
int system(const char *command) { if (command == NULL) return 0; errno = ENOSYS; return -1; }

/* nor process groups, priorities or usage: what nobody tells is an error */
__attribute__((weak)) pid_t getpgid(pid_t) { errno = ENOSYS; return -1; }
__attribute__((weak)) int getpriority(int, unsigned int) { errno = ENOSYS; return -1; }
__attribute__((weak)) int setpriority(int, unsigned int, int) { errno = ENOSYS; return -1; }
__attribute__((weak)) int orx_wasi_getrusage(int, struct orx_wasi_rusage *) { errno = ENOSYS; return -1; }

/* umask: remembered only, WASI applies no permission bits at creation (a host
   that does asks orx_wasi_current_umask()).  It starts as the process's, if the
   host tells it (-1: it does not) */
__attribute__((weak)) int orx_wasi_process_umask(void) { return -1; }
static int orx_wasi_umask = -1;
mode_t orx_wasi_current_umask(void)
{
    if (orx_wasi_umask == -1)
    {
        int told = orx_wasi_process_umask();
        orx_wasi_umask = told == -1 ? 022 : told;
    }
    return (mode_t)orx_wasi_umask;
}
mode_t umask(mode_t m)
{
    mode_t old = orx_wasi_current_umask();
    orx_wasi_umask = (int)(m & 0777);
    return old;
}

/* WASI starts every program in "/": start it where the host says it was run,
   PWD if it is absolute.  A host whose names are not WASI's defines its own. */
__attribute__((weak)) void orx_wasi_initial_directory(void)
{
    const char *pwd = getenv("PWD");
    if (pwd != NULL && pwd[0] == '/') chdir(pwd);
}
__attribute__((constructor)) static void orx_wasi_start_directory(void) { orx_wasi_initial_directory(); }

/* wasi-libc resolves here every name it is given (the linker's --wrap,
   CMakeLists.txt).  It takes an empty name as the current directory: rmdir("")
   removed it.  POSIX says that it is no file at all.  A host that resolves the
   names itself defines its own. */
int __real___wasilibc_find_relpath_alloc(const char *path, const char **abs_prefix, char **relative_buf,
                                         size_t *relative_buf_len, int can_realloc);
__attribute__((weak)) int __wrap___wasilibc_find_relpath_alloc(const char *path, const char **abs_prefix,
                                         char **relative_buf, size_t *relative_buf_len, int can_realloc)
{
    if (*path == '\0')
    {
        errno = ENOENT;
        return -1;
    }
    return __real___wasilibc_find_relpath_alloc(path, abs_prefix, relative_buf, relative_buf_len, can_realloc);
}

/* no parent process that WASI knows of */
__attribute__((weak)) pid_t getppid(void) { return 1; }

/* wasi-libc has no time zones (its localtime() is gmtime()): UTC */
static char orx_wasi_utc[] = "UTC";
__attribute__((weak)) char *tzname[2] = { orx_wasi_utc, orx_wasi_utc };
__attribute__((weak)) void tzset(void) { }

/* getservbyname/getservbyport (netdb.h here) from /etc/services: lines of
   "name port/proto aliases... # comment"; the port in network byte order */
static struct servent *orx_wasi_service(const char *name, int port, const char *proto)
{
    static struct servent se;
    static char line[512], *aliases[16];
    FILE *f = fopen("/etc/services", "r");
    if (f == NULL) return NULL;
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *hash = strchr(line, '#');
        if (hash != NULL) *hash = '\0';
        char *save = NULL;
        char *n = strtok_r(line, " \t\r\n", &save);
        char *pp = strtok_r(NULL, " \t\r\n", &save);
        if (n == NULL || pp == NULL) continue;
        char *slash = strchr(pp, '/');
        if (slash == NULL) continue;
        *slash = '\0';
        int p = atoi(pp);
        char *pr = slash + 1;
        if (proto != NULL && strcmp(proto, pr) != 0) continue;
        int na = 0, match = name == NULL ? p == port : strcmp(n, name) == 0;
        char *a;
        while ((a = strtok_r(NULL, " \t\r\n", &save)) != NULL && na < 15)
        {
            aliases[na++] = a;
            if (name != NULL && strcmp(a, name) == 0) match = 1;
        }
        aliases[na] = NULL;
        if (!match) continue;
        fclose(f);
        se.s_name = n; se.s_aliases = aliases; se.s_proto = pr;
        se.s_port = static_cast<int>(((p & 0xff) << 8) | ((p >> 8) & 0xff));   /* htons */
        return &se;
    }
    fclose(f);
    return NULL;
}
struct servent *getservbyname(const char *name, const char *proto) { return name == NULL ? NULL : orx_wasi_service(name, 0, proto); }
struct servent *getservbyport(int port, const char *proto)
{
    return orx_wasi_service(NULL, ((port & 0xff) << 8) | ((port >> 8) & 0xff), proto);
}

/* The one user of getpwuid() and getpwnam(), as Emscripten's build does it
   (SysProcessEmscripten.cpp): the host's, "name\nhome\nshell", else USER and
   HOME, else "wasi" */
static struct passwd *orx_wasi_user(void)
{
    static char text[1024];
    static struct passwd entry;
    if (orxWasmHostInfo == NULL || orxWasmHostInfo("user", text, sizeof(text)) != 1 ||
        strchr(text, '\n') == NULL || strchr(strchr(text, '\n') + 1, '\n') == NULL)
    {
        const char *user = getenv("USER");
        const char *home = getenv("HOME");
        snprintf(text, sizeof(text), "%s\n%s\n/bin/sh", user != NULL && user[0] != '\0' ? user : "wasi",
                 home != NULL ? home : "/");
    }
    char *dir = strchr(text, '\n');
    *dir++ = '\0';
    char *shell = strchr(dir, '\n');
    *shell++ = '\0';
    entry.pw_name = text;
    entry.pw_passwd = const_cast<char *>("x");
    entry.pw_uid = geteuid();
    entry.pw_gid = getegid();
    entry.pw_gecos = text;
    entry.pw_dir = dir;
    entry.pw_shell = shell;
    return &entry;
}

struct passwd *getpwuid(uid_t uid)
{
    if (uid != geteuid())
    {
        errno = ENOENT;
        return NULL;
    }
    return orx_wasi_user();
}

struct passwd *getpwnam(const char *name)
{
    struct passwd *entry = orx_wasi_user();
    if (name == NULL || strcmp(name, entry->pw_name) != 0)
    {
        errno = ENOENT;
        return NULL;
    }
    return entry;
}

} // extern "C"
