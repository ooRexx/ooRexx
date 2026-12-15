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
 * File names and the end of line under Node: on Windows, a Windows
 * host's.
 */

#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include "SysFile.hpp"
#include "SysFileSystemHosted.hpp"
#include "SysProcessNode.hpp"
#include "SysWasmHost.hpp"

// the open() flag that has Node open a file unshared (node-sharing.js, a
// --js-library of rexx_node), or 0 (other targets that link this file)
EM_JS(int, orxNodeExclusiveFlag, (), {
    return Module['orxNodeExclusive'] | 0;
});

/**
 * The host's file names (SysFileSystemHosted.hpp).
 */
HostFileNames *orxWasmFileNames()
{
    return nodeWindowsHost() ? windowsHostFileNames() : NULL;
}

/**
 * The host's end of line (SysWasmHost.hpp): a Windows host's is CR LF.
 */
extern "C" const char *orxWasmLineEnd(void)
{
    return nodeWindowsHost() ? "\r\n" : NULL;
}

// whether a Windows file has the hidden attribute: Node cannot read a file's
// attributes, so attrib.exe is asked.  Its line is the attributes (letters,
// H for hidden) and then the full name, which starts with a drive or \\.
// 1, 0, or -1 when there is no answer.  (No backslashes in EM_JS code: the
// preprocessor passes them on as they are)
EM_JS(int, wasmFileHidden, (const char *name), {
    try
    {
        var out = require('child_process').execFileSync('attrib.exe', [UTF8ToString(name)],
            {encoding: 'utf8', windowsHide: true, stdio: ['ignore', 'pipe', 'ignore']});
        var line = out.split(String.fromCharCode(10))[0];
        var bs = String.fromCharCode(92);
        var at = line.search(new RegExp('[A-Za-z]:' + bs + bs + '|' + bs + bs + bs + bs));
        if (at < 0) return -1;
        var flags = line.substring(0, at);
        if (!/^[A-Z ]*$/.test(flags)) return -1;
        return flags.indexOf('H') >= 0 ? 1 : 0;
    }
    catch (e)
    {
        return -1;
    }
});
/**
 * The host function for the hidden attribute (SysWasmHost.hpp): only a
 * Windows host has it.
 */
extern "C" int orxWasmFileHidden(const char *name)
{
    return nodeWindowsHost() ? wasmFileHidden(name) : 0;
}

// a Windows file's attributes (ORX_WASM_ATTRIBUTE_*: archive 1, hidden 2,
// read-only 4, system 8) from attrib.exe, which gives those of a whole
// directory at once ("dir\*" /D, its files and directories): they are kept
// until a NULL name, and a name not among them is asked alone; -1 when
// there is no answer.  (No backslashes in EM_JS code)
EM_JS(int, wasmFileAttributes, (const char *name), {
    var path = require('path').win32;
    if (!name)
    {
        globalThis.orxAttributes = undefined;
        return 0;
    }
    var bs = String.fromCharCode(92);
    var start = new RegExp('[A-Za-z]:' + bs + bs + '|' + bs + bs + bs + bs);
    // attrib's lines: the attributes, then a full name
    var read = function(args, into) {
        var out = require('child_process').execFileSync('attrib.exe', args,
            {encoding: 'utf8', windowsHide: true, stdio: ['ignore', 'pipe', 'ignore']});
        out.split(String.fromCharCode(10)).forEach(function(line) {
            line = line.replace(String.fromCharCode(13), '');
            var at = line.search(start);
            if (at < 0) return;
            var flags = line.substring(0, at);
            if (!/^[A-Z ]*$/.test(flags)) return;
            into[path.resolve(line.substring(at)).toLowerCase()] =
                (flags.indexOf('A') >= 0 ? 1 : 0) | (flags.indexOf('H') >= 0 ? 2 : 0) |
                (flags.indexOf('R') >= 0 ? 4 : 0) | (flags.indexOf('S') >= 0 ? 8 : 0);
        });
    };
    try
    {
        var file = path.resolve(UTF8ToString(name));
        var key = file.toLowerCase();
        var dir = path.dirname(file).toLowerCase();
        var known = globalThis.orxAttributes || (globalThis.orxAttributes = {dirs: {}, files: {}});
        if (!(key in known.files) && !known.dirs[dir] && dir !== key)
        {
            known.dirs[dir] = true;
            read([path.join(path.dirname(file), '*'), '/D'], known.files);
        }
        if (!(key in known.files))
        {
            read([file], known.files);
        }
        if (!(key in known.files))
        {
            // a symbolic link whose target does not exist: the link's own
            read([file, '/L'], known.files);
        }
        return key in known.files ? known.files[key] : -1;
    }
    catch (e)
    {
        return -1;
    }
});
/**
 * The host function for SysFileTree's attributes (SysWasmHost.hpp): only a
 * Windows host has them.
 */
extern "C" int orxWasmFileAttributes(const char *name)
{
    return nodeWindowsHost() ? wasmFileAttributes(name) : -1;
}

// set them with attrib.exe, all four named (it does not change read-only
// on a hidden or system file otherwise); 1 when the file has them after,
// 0 when not, -1 when attrib cannot be run
EM_JS(int, wasmSetFileAttributes, (const char *name, int bits), {
    try
    {
        var file = require('path').win32.resolve(UTF8ToString(name));
        var flag = function(bit, letter) { return ((bits & bit) ? '+' : '-') + letter; };
        try
        {
            require('child_process').execFileSync('attrib.exe',
                [flag(1, 'A'), flag(2, 'H'), flag(4, 'R'), flag(8, 'S'), file],
                {windowsHide: true, stdio: 'ignore'});
        }
        catch (e)
        {
            if (e.code === 'ENOENT') return -1;
        }
        return 1;
    }
    catch (e)
    {
        return -1;
    }
});
/**
 * The host function to set them (SysWasmHost.hpp): whether they are set is
 * read back.
 */
extern "C" int orxWasmSetFileAttributes(const char *name, int attributes)
{
    if (!nodeWindowsHost())
    {
        return -1;
    }
    int set = wasmSetFileAttributes(name, attributes);
    if (set <= 0)
    {
        return set;
    }
    wasmFileAttributes(NULL);
    return wasmFileAttributes(name) == attributes ? 1 : 0;
}

// whether a Windows directory tells names apart by case (fsutil file
// setCaseSensitiveInfo): Node cannot read that flag.  The directory is the
// name, or the nearest one above it that exists.  One of its names with
// ASCII letters, the case of those swapped: if the directory lists that too,
// or it is not there, the directory tells them apart; if it is there, it is
// the same name (no identifiers needed: the listing has the names as they
// are).  A directory with no such name: fsutil file queryCaseSensitiveInfo,
// whose message (in the system's language, exit status 0 either way) is
// compared, the directory's name taken out, with the one for the Windows
// directory, which does not.  1, 0, or -1 when there is no answer.
// (No backslashes in EM_JS code)
EM_JS(int, wasmCaseSensitive, (const char *name), {
    var fs = require('fs');
    var path = require('path').win32;
    var swap = function(s) {
        return s.replace(/[A-Za-z]/g, function(c) {
            return c === c.toLowerCase() ? c.toUpperCase() : c.toLowerCase();
        });
    };
    // fsutil's message about a directory, without the directory's name
    var query = function(dir) {
        var out = require('child_process').execFileSync('fsutil.exe',
            ['file', 'queryCaseSensitiveInfo', dir],
            {encoding: 'utf8', windowsHide: true, stdio: ['ignore', 'pipe', 'ignore']}).trim();
        var at = out.toLowerCase().indexOf(dir.toLowerCase());
        return at < 0 ? null : out.substring(0, at) + out.substring(at + dir.length);
    };
    try
    {
        var dir = path.resolve(UTF8ToString(name));
        while (true)
        {
            try
            {
                if (fs.statSync(dir).isDirectory()) break;
            }
            catch (e)
            {
            }
            var up = path.dirname(dir);
            if (up === dir) return -1;
            dir = up;
        }
        var names = fs.readdirSync(dir);
        var listed = new Set(names);
        for (var i = 0; i < names.length; i++)
        {
            var other = swap(names[i]);
            if (other === names[i]) continue;
            if (listed.has(other)) return 1;
            try
            {
                fs.lstatSync(path.join(dir, other));
                return 0;
            }
            catch (e)
            {
                if (e.code === 'ENOENT') return 1;
            }
        }
        var reference = globalThis.orxCaseReference;
        if (reference === undefined)
        {
            // the Windows directory (the interpreter's process.env may not
            // have SystemRoot: then C:'s)
            var windows = path.resolve(process.env.SystemRoot || process.env.windir || 'C:/Windows');
            reference = globalThis.orxCaseReference = fs.statSync(windows).isDirectory() ? query(windows) : null;
        }
        var message = query(dir);
        if (reference === null || message === null) return -1;
        return message === reference ? 0 : 1;
    }
    catch (e)
    {
        return -1;
    }
});
/**
 * The host function for case sensitivity (SysWasmHost.hpp): only a Windows
 * host has it.
 */
extern "C" int orxWasmCaseSensitive(const char *name)
{
    return nodeWindowsHost() ? wasmCaseSensitive(name) : -1;
}

// whether two Windows names are the same existing file: the volume and the
// file's identifier, as Node gives them (64 bits, exact as BigInt).  Two
// that match are the same file on NTFS; ReFS's identifiers have 128 bits,
// so when the names differ, fsutil file queryFileID (which needs no
// administrator) is asked for those.  1, 0 (or one does not exist), or -1
// when there is no answer.  (No backslashes in EM_JS code)
EM_JS(int, wasmSameFile, (const char *name1, const char *name2), {
    var fs = require('fs');
    var path = require('path').win32;
    var id = function(file) {
        var out = require('child_process').execFileSync('fsutil.exe', ['file', 'queryFileID', file],
            {encoding: 'utf8', windowsHide: true, stdio: ['ignore', 'pipe', 'ignore']});
        var found = out.match(/0x[0-9A-Fa-f]{32}/);
        return found ? found[0].toLowerCase() : null;
    };
    try
    {
        var file1 = path.resolve(UTF8ToString(name1));
        var file2 = path.resolve(UTF8ToString(name2));
        var stat1, stat2;
        try
        {
            stat1 = fs.statSync(file1, {bigint: true});
            stat2 = fs.statSync(file2, {bigint: true});
        }
        catch (e)
        {
            return e.code === 'ENOENT' || e.code === 'ENOTDIR' ? 0 : -1;
        }
        if (stat1.ino === 0n || stat2.ino === 0n) return -1;
        if (stat1.dev !== stat2.dev || stat1.ino !== stat2.ino) return 0;
        if (file1 === file2) return 1;
        try
        {
            var id1 = id(file1), id2 = id(file2);
            if (id1 !== null && id2 !== null) return id1 === id2 ? 1 : 0;
        }
        catch (e)
        {
        }
        return 1;
    }
    catch (e)
    {
        return -1;
    }
});
/**
 * The host function for the same file (SysWasmHost.hpp): only a Windows
 * host has it.
 */
extern "C" int orxWasmSameFile(const char *name1, const char *name2)
{
    return nodeWindowsHost() ? wasmSameFile(name1, name2) : -1;
}

/**
 * A Windows host keeps one sharing mode, RX_SH_DENYRW (an OPEN without
 * SHARED, SHAREREAD or SHAREWRITE): the file is opened unshared
 * (node-sharing.js), so that it cannot be opened again while this one is
 * open, and this open fails if it is open already.  libuv has no other
 * sharing mode: the rest share, but they too fail on a file that is open
 * unshared, and libuv says EBUSY for that sharing violation: every open on a
 * Windows host is made here, so that it says EACCES, as natively (ERROR:13,
 * not ERROR:16).  Every other host takes the C library's open().
 */
extern "C" int orxWasmOpen(const char *name, int flags, int mode, int share)
{
    if (!nodeWindowsHost())
    {
        return -2;
    }
    int exclusive = share == RX_SH_DENYRW ? orxNodeExclusiveFlag() : 0;
    int fd = open(name, flags | exclusive, mode);
    if (fd == -1 && errno == EBUSY)
    {
        errno = EACCES;         // a sharing violation, as natively
    }
    return fd;
}
