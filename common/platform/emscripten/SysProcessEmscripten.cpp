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
 * SysProcess for the Emscripten runtime, under Node and in a browser: the
 * host functions (SysWasmHost.hpp) for the interpreter's directory and the
 * platform name, the process ids and the user.
 */

#include "SysProcessEmscripten.hpp"
#include "SysWasmHost.hpp"
#include <emscripten.h>
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/**
 * WASM: the directory of the loaded rexx.js under Node (with a trailing
 * slash) into buf; returns 0 if there is none (browser) or it does not fit.
 * /proc/self/exe would name the node binary, and there is no dladdr().  The
 * Node command-line build puts its `rexx` launcher and rexx.img there.
 * (SysProcessEmscripten.hpp)
 */
EM_JS(int, wasmScriptDirectory, (char *buf, int size), {
    if (typeof process !== 'object' || !process.versions || !process.versions.node ||
        typeof scriptDirectory !== 'string' || typeof require !== 'function' ||
        !require('path').isAbsolute(scriptDirectory))   // as the host's names are
    {
        return 0;
    }
    if (lengthBytesUTF8(scriptDirectory) >= size) return 0;
    stringToUTF8(scriptDirectory, buf, size);
    return 1;
});


/**
 * The host function for .RexxInfo~libraryPath (SysWasmHost.hpp): under Node
 * the directory of rexx.js, if this file system can see it (NODERAWFS).
 */
extern "C" int orxWasmLibraryDirectory(char *buf, int size)
{
    if (wasmScriptDirectory(buf, size) && access(buf, F_OK) == 0)
    {
        return 1;
    }
    // The browser runtime (the target rexx_web) cannot see rexx.js: the executable
    // (rexx.wasm and rexx.js) was loaded from a URL, or the browser's cache,
    // not from the program's file system, so there is no File to give for it
    // (.RexxInfo~executable stays .nil).  Its library is the directory it
    // preloads the extension classes into, which is in that file system.
    const char *preloaded = "/usr/lib/ooRexx/";
    if (access(preloaded, F_OK) == 0 && (int)strlen(preloaded) < size)
    {
        strcpy(buf, preloaded);
        return 1;
    }
    return 0;
}


/**
 * What runs this module: 1 Node (anything that says it is Node, as Deno and
 * Bun do), 2 a browser (a page or a worker), 0 something else.
 */
EM_JS(int, wasmHostKind, (), {
    if (typeof process === 'object' && process.versions && process.versions.node)
    {
        return 1;
    }
    if (typeof window === 'object' || typeof importScripts === 'function')
    {
        return 2;
    }
    return 0;
});

/**
 * The host function for PARSE SOURCE and .RexxInfo~platform
 * (SysWasmHost.hpp): the same rexx.wasm serves Node and the browsers, so the
 * name is what runs it, NODE or BROWSER, and EMSCRIPTEN when it is neither.
 */
extern "C" const char *orxWasmPlatformName()
{
    static int kind = -1;              // asked once (the same in every thread)
    if (kind < 0)
    {
        kind = wasmHostKind();
    }
    return kind == 1 ? "NODE" : kind == 2 ? "BROWSER" : "EMSCRIPTEN";
}

/**
 * What the host says about itself (orxWasmHostInfo() below): the answer, or
 * undefined for none.  Under Node, SysVersion() is what native ooRexx says on
 * that machine (uname()'s system name and release; "Windows" and the version
 * on Windows); in a browser it is BROWSER, and neither the browser's version
 * nor its engine's is given: no answer is both true and the same in every
 * browser (navigator.userAgent can be anything, navigator.userAgentData is
 * Chromium's), so only the engine is named, from what each one has.
 */
EM_JS(int, wasmHostInfo, (const char *key, char *buf, int size), {
    var k = UTF8ToString(key);
    var v;
    if (typeof process === 'object' && process.versions && process.versions.node)
    {
        var bun = !!process.versions.bun;
        if (k === 'sysversion')
        {
            if (typeof require !== 'function') return 0;
            try
            {
                var os = require('os');
                var type = os.type();
                v = (type === 'Windows_NT' ? 'Windows' : type) + ' ' + os.release();
            }
            catch (e)
            {
                return 0;
            }
        }
        else if (k === 'runtime') v = bun ? 'JavaScriptCore' : 'V8';
        else if (k === 'runtimeversion') v = bun ? (process.versions.webkit || '') : (process.versions.v8 || '');
        else if (k === 'hostversion') v = process.versions.node;
    }
    else if (typeof window === 'object' || typeof importScripts === 'function')
    {
        if (k === 'sysversion') v = 'BROWSER';
        else if (k === 'runtimeversion' || k === 'hostversion') v = '';
        else if (k === 'runtime')
        {
            var ua = typeof navigator === 'object' && navigator.userAgent || '';
            if (typeof InternalError === 'function') v = 'SpiderMonkey';
            else if (typeof navigator === 'object' && navigator.userAgentData) v = 'V8';
            else if (/AppleWebKit/.test(ua) && !/Chrome|Chromium/.test(ua)) v = 'JavaScriptCore';
            else if (/Chrome|Chromium/.test(ua)) v = 'V8';
            else v = '';
        }
    }
    if (typeof v !== 'string' || lengthBytesUTF8(v) >= size) return 0;
    stringToUTF8(v, buf, size);
    return 1;
});

/**
 * The host function for SysVersion() and wasmsystem.cls (SysWasmHost.hpp).
 */
extern "C" int orxWasmHostInfo(const char *key, char *buf, int size)
{
    return key != NULL && buf != NULL && size > 0 ? wasmHostInfo(key, buf, size) : 0;
}

/*
 * WASM: Emscripten's libc has no passwd database (getpwnam()/getpwuid() always
 * fail), so USERID(), "cd ~user" and the like would find no user.  The link
 * wraps both functions (-Wl,--wrap=getpwnam,--wrap=getpwuid) to provide the one
 * user the process runs as: under Node the host user (os.userInfo()), in the
 * browser the synthetic user "wasm" with $HOME as its home directory.
 */
EM_JS(int, wasmUserInfo, (char *buf, int size), {
    if (typeof process !== 'object' || !process.versions || !process.versions.node ||
        typeof require !== 'function')
    {
        return 0;
    }
    try
    {
        var u = require('os').userInfo();
        var text = u.username + '\n' + u.homedir + '\n' + (u.shell || '/bin/sh');
        if (lengthBytesUTF8(text) >= size) return 0;
        stringToUTF8(text, buf, size);
        return 1;
    }
    catch (e)
    {
        return 0;
    }
});

static struct passwd *wasmCurrentUser()
{
    static char text[1024];
    static struct passwd entry;
    if (!wasmUserInfo(text, sizeof(text)))
    {
        const char *home = getenv("HOME");
        snprintf(text, sizeof(text), "wasm\n%s\n/bin/sh", home != NULL ? home : "/");
    }
    char *dir = strchr(text, '\n');
    *dir++ = '\0';
    char *shell = strchr(dir, '\n');
    *shell++ = '\0';
    entry.pw_name = text;
    entry.pw_passwd = (char *)"x";
    entry.pw_uid = geteuid();
    entry.pw_gid = getegid();
    entry.pw_gecos = text;
    entry.pw_dir = dir;
    entry.pw_shell = shell;
    return &entry;
}

extern "C" struct passwd *__wrap_getpwuid(uid_t uid)
{
    if (uid != geteuid())
    {
        errno = ENOENT;
        return NULL;
    }
    return wasmCurrentUser();
}

extern "C" struct passwd *__wrap_getpwnam(const char *name)
{
    struct passwd *entry = wasmCurrentUser();
    if (name == NULL || strcmp(name, entry->pw_name) != 0)
    {
        errno = ENOENT;
        return NULL;
    }
    return entry;
}
