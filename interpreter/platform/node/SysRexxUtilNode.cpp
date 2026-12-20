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
#include <string.h>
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
// not asked for; it is put back as it was.  -2: there is no way, and nothing
// was changed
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
// On a Windows host, the bytes of the next key, at most size, in Node's raw
// mode: one read, which waits for the first and gives what there is with it.
// The number of bytes; -1, none (the end, or an error); -2, there is no way
EM_JS(int, wasmReadKeyBytes, (unsigned char *buf, int size), {
    var fs = require('fs');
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
        var bytes = Buffer.alloc(size);
        for (;;)
        {
            try
            {
                var count = fs.readSync(0, bytes, 0, size, null);
                HEAPU8.set(bytes.subarray(0, count), buf);
                return count > 0 ? count : -1;
            }
            catch (e)
            {
                if (e.code !== 'EAGAIN' && e.code !== 'EINTR') return -1;
                Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 10);
            }
        }
    }
    finally { terminal.setRawMode(false); }
});
EM_JS(void, wasmEchoKey, (int key), {
    try { require('fs').writeSync(1, Buffer.from([key])); } catch (e) { }
});


/**
 * The second byte of an extended key, as _getch() gives it.
 *
 * @param final    The last character of the terminal's sequence.
 * @param number   Its number, for a sequence that ends with "~".
 * @param modifier 0 none, 1 Shift, 2 Ctrl, 3 Alt.
 * @param first    Receives the first byte, 0 or 0xE0.
 *
 * @return The second byte; 0 if this is none of these keys.
 */
static int extendedKey(int final, int number, int modifier, int &first)
{
    static const struct
    {
        char final;                 // ESC [ final, or ESC [ number ~
        unsigned char number;
        unsigned char codes[4];     // alone, with Shift, with Ctrl, with Alt
    } keys[] =
    {
        { 'A', 0, { 0x48, 0x48, 0x8D, 0x98 } },      // Up
        { 'B', 0, { 0x50, 0x50, 0x91, 0xA0 } },      // Down
        { 'C', 0, { 0x4D, 0x4D, 0x74, 0x9D } },      // Right
        { 'D', 0, { 0x4B, 0x4B, 0x73, 0x9B } },      // Left
        { 'H', 0, { 0x47, 0x47, 0x77, 0x97 } },      // Home
        { 'F', 0, { 0x4F, 0x4F, 0x75, 0x9F } },      // End
        { '~', 2, { 0x52, 0x52, 0x92, 0xA2 } },      // Insert
        { '~', 3, { 0x53, 0x53, 0x93, 0xA3 } },      // Delete
        { '~', 5, { 0x49, 0x49, 0x86, 0x99 } },      // Page Up
        { '~', 6, { 0x51, 0x51, 0x76, 0xA1 } },      // Page Down
        { '~', 23, { 0x85, 0x87, 0x89, 0x8B } },     // F11
        { '~', 24, { 0x86, 0x88, 0x8A, 0x8C } },     // F12
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
    {
        if (keys[i].final == final && keys[i].number == (final == '~' ? number : 0))
        {
            // F11 and F12 begin with 0xE0 also with Alt
            first = modifier == 3 && keys[i].number < 23 ? 0 : 0xE0;
            return keys[i].codes[modifier];
        }
    }

    // F1 to F10
    static const unsigned char functionKeys[4] = { 0x3B, 0x54, 0x5E, 0x68 };
    static const unsigned char numbers[6] = { 15, 17, 18, 19, 20, 21 };
    int function = -1;
    if (final >= 'P' && final <= 'S')
    {
        function = final - 'P';
    }
    for (int i = 0; final == '~' && i < 6; i++)
    {
        if (numbers[i] == number)
        {
            function = 4 + i;
        }
    }
    if (function < 0)
    {
        return 0;
    }
    first = 0;
    return functionKeys[modifier] + function;
}


/**
 * A key on a Windows host, as native SysGetKey() gives it there (_getch()).
 * Node gives a terminal's sequence for a key that is no character (ESC [ A,
 * the Up key): here it becomes the two bytes of _getch(), in two calls.  Esc
 * alone and the start of a sequence are told apart by what comes in the same
 * read, so up to two characters typed ahead may be read with the key: they
 * are for the next key, or for the next line (node-pre.js, orxKeysAhead).
 * What cannot be as natively: a key that is no character is lost if it is
 * pressed while no SysGetKey() waits for it (the console is not in raw mode
 * then), and Ctrl+Backspace is Ctrl+H.
 */
static int readWindowsKey(int echo)
{
    static unsigned char rest[32];      // what is left of the last key
    static int restCount = 0;
    if (restCount > 0)
    {
        int key = rest[0];
        memmove(rest, rest + 1, --restCount);
        return key;
    }

    unsigned char bytes[sizeof(rest)];
    int count = MAIN_THREAD_EM_ASM_INT({
        var ahead = (globalThis.orxKeysAhead || []).splice(0, 3);
        HEAPU8.set(ahead, $0);
        return ahead.length;
    }, bytes);
    if (count == 0)
    {
        count = wasmReadKeyBytes(bytes, 3);
        if (count < 0)
        {
            return count;
        }
    }

    int key = bytes[0];
    int used = 1;
    if (key == 0x1B && count >= 3 && (bytes[1] == '[' || bytes[1] == 'O'))
    {
        // the rest of the sequence, which is there already
        while (bytes[1] == '[' && (bytes[count - 1] < 0x40 || bytes[count - 1] > 0x7E) &&
               count < (int)sizeof(bytes) && wasmReadKeyBytes(bytes + count, 1) == 1)
        {
            count++;
        }
        used = count;
        int numbers[2] = { 0, 0 };
        int which = 0;
        for (int i = 2; i < count - 1; i++)
        {
            if (bytes[i] == ';')
            {
                which = 1;
            }
            else if (bytes[i] >= '0' && bytes[i] <= '9')
            {
                numbers[which] = numbers[which] * 10 + bytes[i] - '0';
            }
        }
        // 1 and a bit each for Shift, Alt and Ctrl; _getch() looks at Alt first
        int bits = numbers[1] > 0 ? numbers[1] - 1 : 0;
        int modifier = (bits & 2) != 0 ? 3 : (bits & 4) != 0 ? 2 : bits & 1;
        int first = 0;
        int second = extendedKey(bytes[count - 1], numbers[0], modifier, first);
        if (second != 0)
        {
            rest[0] = (unsigned char)second;
            restCount = 1;
            return first;
        }
        if (bytes[count - 1] == 'Z')    // Shift+Tab
        {
            return '\t';
        }
        // another sequence: its bytes, one by one
        restCount = count - 1;
        memcpy(rest, bytes + 1, restCount);
        return key;
    }
    if (key == 0x1B && count >= 2 && bytes[1] != 0x1B)
    {
        key = bytes[1];                 // Alt and a character: the character
        used = 2;
    }
    else if (key == 0x7F)
    {
        key = '\b';                     // the Backspace key
    }
    else if (key == 0)
    {
        rest[0] = 0x03;                 // Ctrl+@, an extended key for _getch()
        restCount = 1;
    }

    if (used < count)
    {
        MAIN_THREAD_EM_ASM({
            globalThis.orxKeysAhead = Array.from(HEAPU8.subarray($0, $0 + $1)).concat(globalThis.orxKeysAhead || []);
        }, bytes + used, count - used);
    }
    if (echo && key >= ' ')
    {
        wasmEchoKey(key);
    }
    return key;
}


/**
 * The host function for SysGetKey() (SysWasmHost.hpp).
 */
extern "C" int orxWasmReadKey(int echo)
{
    return nodeWindowsHost() ? readWindowsKey(echo) : wasmReadKey(echo);
}
