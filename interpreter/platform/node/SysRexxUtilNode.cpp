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
 * RexxUtil under Node: the keys of the terminal, and what a Windows host
 * answers.
 */

#include <emscripten.h>
#include "SysProcessNode.hpp"
#include "SysRexxUtilHosted.hpp"
#include "SysWasmHost.hpp"

/**
 * The host's RexxUtil (SysRexxUtilHosted.hpp): a Windows host's, or Unix.
 */
HostRexxUtil *orxWasmRexxUtil()
{
    return nodeWindowsHost() ? windowsHostRexxUtil() : NULL;
}


// the text Windows has for an error code: Node cannot ask for it, so net.exe
// is asked (net helpmsg), its output in UTF-8.  The text comes between empty
// lines, in lines of the console's width.  Kept, by code.  (No backslashes in
// EM_JS code: the preprocessor passes them on as they are)
EM_JS(int, wasmErrorText, (int code, char *buf, int size), {
    var known = globalThis.orxErrorTexts || (globalThis.orxErrorTexts = {});
    if (!(code in known))
    {
        known[code] = "";
        if (code >= 0)
        {
            try
            {
                var out = require('child_process').execFileSync('cmd.exe',
                    ['/d', '/c', 'chcp 65001 >nul & net helpmsg ' + code],
                    {encoding: 'utf8', windowsHide: true, stdio: ['ignore', 'pipe', 'ignore']});
                known[code] = out.split(String.fromCharCode(13)).join('').split(String.fromCharCode(10))
                    .map(function(line) { return line.trim(); }).join(' ').trim();
            }
            catch (e) { }                // no such message: it has no text
        }
    }
    stringToUTF8(known[code], buf, size);
    return 1;
});
/**
 * The host function for the texts of error codes (SysWasmHost.hpp).
 */
extern "C" int orxWasmErrorText(int code, char *buf, int size)
{
    return nodeWindowsHost() ? wasmErrorText(code, buf, size) : 0;
}


EM_JS(double, wasmFileCreationTime, (const char *name), {
    try { return Math.floor(require('fs').statSync(UTF8ToString(name)).birthtimeMs / 1000); } catch (e) { return NaN; }
});
/**
 * The host function for the creation time of a file (SysWasmHost.hpp).
 */
extern "C" int orxWasmFileCreationTime(const char *name, long long *seconds)
{
    double time = wasmFileCreationTime(name);
    if (time != time)
    {
        return 0;
    }
    *seconds = (long long)time;
    return 1;
}


// the next key of the terminal of the standard input.  On Unix, stty sets
// the terminal, as SysGetKey() natively does itself: no lines, and no echo if
// not asked for; it is put back as it was.  On Windows, Node's raw mode (which
// has no echo: it is made here).  -2: there is no way, and nothing was changed
EM_JS(int, wasmReadKey, (int echo), {
    if (!(typeof process === 'object' && process.versions && process.versions.node)) return -2;
    var fs = require('fs');
    var byte = Buffer.alloc(1);
    var read = function(fd) {
        for (;;)
        {
            try { return fs.readSync(fd, byte, 0, 1, null) === 1 ? byte[0] : -1; }
            catch (e)
            {
                if (e.code === 'EOF') return -1;
                if (e.code !== 'EAGAIN' && e.code !== 'EINTR') throw e;
                Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 10);
            }
        }
    };
    if (process.platform === 'win32')
    {
        var terminal = globalThis.orxTerminal;
        try
        {
            if (!terminal)
            {
                terminal = globalThis.orxTerminal = new (require('tty').ReadStream)(0);
                terminal.unref();
            }
            terminal.setRawMode(true);
        }
        catch (e) { return -2; }
        try
        {
            var key = read(0);
            if (echo && key >= 32) fs.writeSync(1, byte);
            return key;
        }
        catch (e) { return -1; }
        finally { terminal.setRawMode(false); }
    }
    var tty;
    var saved;
    var stty = function(args) {
        return require('child_process').execFileSync('stty', args, {encoding: 'latin1', stdio: [tty, 'pipe', 'ignore']});
    };
    try
    {
        tty = fs.openSync('/dev/tty', 'r');
        saved = stty(['-g']).trim();
        stty(['-icanon', echo ? 'echo' : '-echo', 'min', '1', 'time', '0']);
    }
    catch (e)
    {
        if (tty !== undefined) fs.closeSync(tty);
        return -2;
    }
    try { return read(tty); }
    catch (e) { return -1; }
    finally
    {
        try { stty([saved]); } catch (e) { }
        fs.closeSync(tty);
    }
});
/**
 * The host function for SysGetKey() (SysWasmHost.hpp).
 */
extern "C" int orxWasmReadKey(int echo)
{
    return wasmReadKey(echo);
}
