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
 * External commands under Node: they run as processes of the host; on
 * Windows, through cmd.exe.
 */

#include "RexxCore.h"
#include "SystemCommandsHosted.hpp"
#include "SysProcessNode.hpp"
#include "SysWasmHost.hpp"
#include "Utilities.hpp"
#include <emscripten.h>
#include <stdlib.h>
#include <string.h>

/*
 * External commands under Node: the host functions of SysWasmHost.hpp.
 *
 * Under Node a command runs as a real host process through
 * child_process.spawnSync().  The interpreter runs on a pthread
 * (PROXY_TO_PTHREAD), i.e. a Node worker thread, where blocking is legal, so
 * the call is made directly on the calling thread: concurrent Rexx threads
 * can run commands at the same time and the JS main thread stays free.
 * Without redirection the child inherits the real stdin/stdout/stderr; with
 * ADDRESS ... WITH redirection INPUT is passed as a buffer and OUTPUT/ERROR
 * are collected as buffers.  Interleaved OUTPUT+ERROR (same target) is done
 * by a tiny sh wrapper that does 2>&1 and then exec's the original argv, so
 * argv is preserved exactly.
 *
 * The child gets the interpreter's environment (environ, as changed by
 * SET/EXPORT/VALUE(...,'ENVIRONMENT'); if PATH is still Emscripten's default
 * "/", the host PATH) and current directory, provided the
 * latter exists on the host (it does with NODERAWFS; with MEMFS it may not,
 * then the child starts in the Node process' directory).
 *
 * In the browser there are no processes: commands fail closed (FAILURE,
 * RC 127), as before.
 *
 * Results (OUTPUT/ERROR buffers) are kept in a per-thread JS global between
 * the run and the copy calls; each JS worker has its own globalThis, and a
 * thread runs one command at a time.
 */

EM_JS(int, wasmNodeCommandRun, (char **argv, char **envp, const char *cwd,
                                const char *input, int inputLength, int flags), {
    if (typeof process !== 'object' || !process.versions || !process.versions.node ||
        typeof require !== 'function')
    {
        return -100000;                        // no processes in the browser
    }
    var cp = require('child_process');
    var fs = require('fs');
    var os = require('os');
    var u32 = new Uint32Array(wasmMemory.buffer);
    var strings = function(p) {
        var list = [];
        if (!p) return list;
        for (var i = p >> 2; u32[i] !== 0; i++) list.push(UTF8ToString(u32[i]));
        return list;
    };
    var args = strings(argv);
    var env = {};
    strings(envp).forEach(function(e) {
        var eq = e.indexOf('=');
        if (eq > 0) env[e.substring(0, eq)] = e.substring(eq + 1);
    });
    // a runtime that did not import the host environment (the MEMFS build)
    // has Emscripten's default PATH=/; search the host PATH then
    if ((env.PATH === undefined || env.PATH === '/') && process.env.PATH)
    {
        env.PATH = process.env.PATH;
    }
    var dir = cwd ? UTF8ToString(cwd) : undefined;
    try { if (!dir || !fs.statSync(dir).isDirectory()) dir = undefined; }
    catch (e) { dir = undefined; }

    var file = args[0];
    var rest = args.slice(1);
    var win = process.platform === 'win32';
    var same = null;                           // Windows: the file for OUTPUT+ERROR
    if (win && !(flags & 16))
    {   // Windows, a program run directly (ADDRESS PATH, or a shell such as
        // bash): Node finds an .exe in PATH, but a .cmd or .bat (npm's
        // command shims, rexx.cmd ...) only runs through cmd.exe.  Look the
        // name up as cmd.exe would (current directory, PATH, PATHEXT); no
        // backslashes or double quotes in regular expressions in EM_JS code
        var pth = require('path'), bs = String.fromCharCode(92), dq = String.fromCharCode(34);
        var exts = (env.PATHEXT || '.COM;.EXE;.BAT;.CMD').split(';');
        var named = file.indexOf('/') >= 0 || file.indexOf(bs) >= 0 || file.indexOf(':') >= 0;
        var dirs = named ? [''] : [dir || process.cwd()].concat((env.PATH || '').split(';'));
        var found = null;
        for (var di = 0; di < dirs.length && !found; di++)
        {
            if (!named && !dirs[di]) continue;
            var cands = (pth.extname(file) ? [''] : []).concat(exts);
            for (var ei = 0; ei < cands.length && !found; ei++)
            {
                var c = dirs[di] ? pth.join(dirs[di], file + cands[ei]) : file + cands[ei];
                try { if (fs.statSync(c).isFile()) found = c; } catch (e) { }
            }
        }
        var low = found ? found.toLowerCase() : '';
        if (found && (low.endsWith('.cmd') || low.endsWith('.bat')))
        {
            var quote = function(a) {
                var special = ' &|<>^()%!,;=' + dq + String.fromCharCode(9);
                var need = a.length === 0;
                for (var i = 0; i < a.length && !need; i++) need = special.indexOf(a.charAt(i)) >= 0;
                return need ? dq + a.split(dq).join(dq + dq) + dq : a;
            };
            rest = ['/d', '/s', '/c', dq + [found].concat(rest).map(quote).join(' ') + dq];
            file = env.COMSPEC || 'cmd.exe';
            flags |= 16;
        }
        else if (found)
        {
            file = found;
        }
    }
    if ((flags & 8) && !win)
    {   // OUTPUT and ERROR interleaved into one target
        rest = ['-c', 'exec 2>&1; exec "$0" "$@"', file].concat(rest);
        file = '/bin/sh';
    }
    else if (flags & 8)
    {   // Windows has no /bin/sh: both go to one file, opened once
        try
        {
            same = { name: require('path').join(os.tmpdir(), 'orx-wasm-cmd-' + process.pid + '-' +
                                                Date.now() + '-' + Math.random().toString(36).slice(2)) };
            same.fd = fs.openSync(same.name, 'w+');
        }
        catch (e)
        {
            return -100001;                    // WASM_CMD_NOT_STARTED
        }
    }
    var options = {
        cwd: dir, env: env, argv0: args[0],
        maxBuffer: 0x7fffffff,
        windowsVerbatimArguments: !!(flags & 16),
        windowsHide: true,
        stdio: [(flags & 1) ? 'pipe' : 'inherit',
                same ? same.fd : (flags & 2) ? 'pipe' : 'inherit',
                same ? same.fd : ((flags & 4) && !(flags & 8)) ? 'pipe' : 'inherit']
    };
    if (flags & 1)
    {
        options.input = inputLength > 0 ?
            Buffer.from(new Uint8Array(wasmMemory.buffer, input, inputLength)) :
            Buffer.alloc(0);
    }
    globalThis.__orxCmd = null;
    var r;
    try
    {
        // throws synchronously for bad arguments, e.g. an empty command
        // name (ADDRESS PATH ''); natively posix_spawnp() fails: FAILURE
        r = cp.spawnSync(file, rest, options);
    }
    catch (e)
    {
        if (same)
        {
            try { fs.closeSync(same.fd); fs.unlinkSync(same.name); } catch (e2) { }
        }
        return -100001;                        // WASM_CMD_NOT_STARTED
    }
    if (same)
    {
        try { r.stdout = fs.readFileSync(same.name); } catch (e) { r.stdout = null; }
        try { fs.closeSync(same.fd); fs.unlinkSync(same.name); } catch (e) { }
    }
    globalThis.__orxCmd = [r.stdout || null, r.stderr || null];
    if (r.error)
    {
        // EPIPE: the command did not read all of INPUT -- not an error
        if (r.error.code === 'EPIPE' && r.status !== null) return r.status;
        return -100001;                        // could not start: WASM_CMD_NOT_STARTED
    }
    if (r.status !== null) return r.status;
    var sig = r.signal ? (os.constants.signals[r.signal] || 1) : 1;
    return -sig;
});

// length of the collected OUTPUT (0) or ERROR (1) buffer
EM_JS(int, wasmNodeCommandResultLength, (int which), {
    var res = globalThis.__orxCmd;
    return (res && res[which]) ? res[which].length : 0;
});

// copy the collected OUTPUT (0) or ERROR (1) buffer to buf, then drop it
EM_JS(void, wasmNodeCommandResultCopy, (int which, char *buf), {
    var res = globalThis.__orxCmd;
    if (res && res[which])
    {
        new Uint8Array(wasmMemory.buffer).set(res[which], buf);
        res[which] = null;
    }
});

extern "C" int orxWasmCommandRun(char **argv, char **envp, const char *cwd,
                                 const char *input, int inputLength, int flags)
{
    return wasmNodeCommandRun(argv, envp, cwd, input, inputLength, flags);
}

extern "C" int orxWasmCommandResultLength(int which)
{
    return wasmNodeCommandResultLength(which);
}

extern "C" void orxWasmCommandResultCopy(int which, char *buf)
{
    wasmNodeCommandResultCopy(which, buf);
}


/**
 * The host's shell (SystemCommandsHosted.hpp): on Windows, a Windows host's.
 */
HostShell *orxWasmShell()
{
    return nodeWindowsHost() ? windowsHostShell() : NULL;
}
