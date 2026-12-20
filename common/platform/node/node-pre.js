/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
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
// Pre-js of the Node command line (the target rexx_node,
// cmake/wasm-emscripten.cmake).

// SIGINT (Ctrl-C), SIGTERM and SIGHUP become a HALT in the running program,
// as natively (signalHandler() in SystemInterpreter.cpp), instead of Node's
// default, which ends the process: orxWasmSignal() posts the HALT.  As
// natively, they never end the process once the runtime is up (SIGQUIT,
// Ctrl-\, still does); before that, Node's default.  Only for rexx itself:
// rexxc, rxqueue, rxsubcom and the rxapi daemon (--orx-wasm-*) keep Node's
// default.
if (!ENVIRONMENT_IS_PTHREAD && !/^--orx-wasm-/.test(process.argv[2] || ''))
{
  // a Windows host, as ooRexx for Windows (WinConsoleCtrlHandler()): Ctrl-C
  // raises HALT, but ends the process if a HALT is still pending, and
  // Ctrl-Break is ignored; console close and logoff are left to the system
  var orxWindows = process.platform === 'win32';
  var orxSignals = orxWindows ? { SIGINT: 2, SIGBREAK: 21 } : { SIGINT: 2, SIGTERM: 15, SIGHUP: 1 };
  var orxOnSignal = function(name) {
    if (typeof _orxWasmSignal === 'function' && runtimeInitialized)
    {
      if (!orxWindows)
      {
        _orxWasmSignal(orxSignals[name]);
        return;
      }
      if (name === 'SIGBREAK' || _orxWasmSignal(orxSignals[name])) return;
      process.exit(-1073741510);       // STATUS_CONTROL_C_EXIT, as natively
    }
    for (var s in orxSignals) process.removeAllListeners(s);
    process.kill(process.pid, name);
  };
  for (var s in orxSignals) process.on(s, orxOnSignal);
}

Module['preRun'] = (Module['preRun'] || []).concat([function() {
  // the host environment is the environment of the Rexx process.  Windows:
  // the names in upper case (Path -> PATH), as the interpreter's Unix code
  // asks for them; Windows treats them case-insensitively anyway
  for (var k in process.env) ENV[k] = process.env[k];
  // the files and directories the interpreter makes have the modes that the
  // process's umask leaves; the C library would take 022 away too
  if (process.platform !== 'win32' && typeof SYSCALLS === 'object') SYSCALLS.currentUmask = process.umask();
  // Windows: the names in upper case (Path -> PATH), as the interpreter's Unix
  // code asks for them (SystemInterpreter::getEnvironmentVariable() upper-cases
  // too); Windows treats them case-insensitively anyway.  Emscripten builds
  // environ from process.env itself, whose names keep their case, so give it
  // the list; the hidden =C: entries are left out
  if (process.platform === 'win32' && typeof getEnvStrings === 'function')
  {
    var seen = {}, strings = [];
    for (var n in process.env)
    {
      var u = n.toUpperCase();
      if (u.charAt(0) === '=' || seen[u]) continue;
      seen[u] = true;
      strings.push(u + '=' + process.env[n]);
    }
    getEnvStrings.strings = strings;
  }
  // Windows: "file/" names a directory (ooRexx #1940 keeps the separator), as
  // on Unix: a name ending in a separator that is not a directory is ENOTDIR,
  // and creating anything but a directory under such a name is EISDIR.
  // Windows ignores the separator, and would find or create "file" (on Unix
  // the kernel answers; web-pre.js does the same for MEMFS)
  if (process.platform === 'win32')
  {
    var ENOTDIR = 54, EISDIR = 31, O_CREAT = 64;
    var trailing = function(path) {
      if (typeof path !== 'string' || path.length < 2) return false;
      var c = path.charAt(path.length - 1);
      return c === '/' || c === String.fromCharCode(92);
    };
    var isDir = function(path) {     // undefined if it does not exist
      try { return fs.statSync(path).isDirectory(); } catch (e) { return undefined; }
    };
    var origLookupPath = FS.lookupPath, origStat = FS.stat, origOpen = FS.open, origMknod = FS.mknod;
    FS.lookupPath = function(path, opts) {
      if (trailing(path) && !(opts && opts.parent) && isDir(path) === false) throw new FS.ErrnoError(ENOTDIR);
      return origLookupPath(path, opts);
    };
    FS.stat = function(path, dontFollow) {
      if (trailing(path) && isDir(path) === false) throw new FS.ErrnoError(ENOTDIR);
      return origStat(path, dontFollow);
    };
    FS.open = function(path, flags, mode) {
      if (trailing(path)) {
        var d = isDir(path);
        if (d === false) throw new FS.ErrnoError(ENOTDIR);
        var f = typeof flags === 'string' ? (flags.indexOf('w') >= 0 || flags.indexOf('a') >= 0) : (flags & O_CREAT);
        if (d === undefined && f) throw new FS.ErrnoError(EISDIR);
      }
      return origOpen(path, flags, mode);
    };
    FS.mknod = function(path, mode, dev) {
      if (trailing(path) && !FS.isDir(mode)) throw new FS.ErrnoError(EISDIR);
      return origMknod(path, mode, dev);
    };
  }
  // Windows: a period or a space at the end of a name goes as Windows takes
  // it.  Windows drops them when it normalizes a path, but Node gives it every
  // name with \\?\, which skips that, and would make "f." or "f " (files
  // that most programs cannot open).  A name that ends in one period loses
  // it ("d.\x" is d\x, but "d..\x" stays), and the last name loses every
  // period and space at its end ("a. ." is a); a name that starts with \\?\
  // goes as it is.  The interpreter does the same to the names it qualifies
  // (WindowsFileNames, platform/hosted/SysFileSystemWindowsHost.cpp); this is
  // for those it does not (SysMkDir("d.")).  A device's name (NUL, COM1...)
  // goes as \\.\NUL, which Node opens as the device
  if (process.platform === 'win32')
  {
    var BACKSLASH = String.fromCharCode(92);
    var windowsName = function(path) {
      if (typeof path !== 'string' || path.slice(0, 4) === BACKSLASH + BACKSLASH + '?' + BACKSLASH) return path;
      var parts = path.split(/([\\/])/);              // the names at even indices
      var first = /^[\\/][\\/]/.test(path) ? 8 : 0;  // \\server\share stay
      var last = parts.length - 1;
      for (var i = first; i <= last; i += 2) {
        var s = parts[i];
        if (s === '' || s === '.' || s === '..') continue;
        parts[i] = i === last ? s.replace(/[. ]+$/, '') : s.replace(/([^.])\.$/, '$1');
      }
      // "..." is the current directory (and "" stays "")
      var name = parts.join('');
      if (name === '' && path !== '') return '.';
      // a device as the last name on a drive (dir\nul:) is the device, as
      // WindowsFileNames::deviceName() takes it; Node would make a file NUL
      var device = first ? null : /(?:^|[\\/:])(nul|con|aux|prn|conin\$|conout\$|com[1-9]|lpt[1-9]):?[. ]*$/i.exec(name);
      return device ? BACKSLASH + BACKSLASH + '.' + BACKSLASH + device[1] : name;
    };
    // the functions of FS that take names (NODERAWFS's), and which arguments
    var named = {lookupPath: [0], chdir: [0], mknod: [0], mkdir: [0], symlink: [1],
                 link: [0, 1], rename: [0, 1], rmdir: [0], readdir: [0], unlink: [0],
                 readlink: [0], stat: [0], statfs: [0], chmod: [0], chown: [0],
                 truncate: [0], utime: [0], open: [0]};
    Object.keys(named).forEach(function(f) {
      var orig = FS[f], at = named[f];
      if (typeof orig !== 'function') return;
      FS[f] = function() {
        var args = Array.prototype.slice.call(arguments);
        at.forEach(function(i) { args[i] = windowsName(args[i]); });
        return orig.apply(this, args);
      };
    });
    // Windows says that a device named as a file (NUL, COM1) exists, and is
    // a file, whether it is there or not (GetFileAttributes()); Node says a
    // character device, or fails (CON).  The same, but for a name written
    // as \\.\NUL, which native ooRexx does not take as a file either
    var plainFile = function() {
      var st = fs.statSync(process.execPath);
      var file = Object.create(Object.getPrototypeOf(st));
      return Object.assign(file, st, {mode: 33206, size: 0, blocks: 0, nlink: 1});   // 0100666
    };
    // A named pipe (\\.\pipe\name, or another computer's): what asks for it
    // by its name connects to it, and uses up the instance that its server is
    // waiting on (native ooRexx's #2265).  So only open() may: the list of the
    // pipes says whether there is one, and it is a file, as natively
    var isPipe = function(path) {
      return typeof path === 'string' && /^[\\/]{2}[^\\/]+[\\/]pipe[\\/]./i.test(path);
    };
    var pipeExists = function(path) {
      var parts = /^([\\/]{2}[^\\/]+[\\/]pipe[\\/])(.*)$/i.exec(path);
      var key = function(name) { return name.split('/').join(BACKSLASH).toLowerCase(); };
      try { return fs.readdirSync(parts[1]).some(function(name) { return key(name) === key(parts[2]); }); }
      catch (e) { return false; }
    };
    var pipeLookupPath = FS.lookupPath;
    FS.lookupPath = function(path, opts) {
      if (!isPipe(path) || (opts && opts.parent)) return pipeLookupPath(path, opts);
      if (!pipeExists(path)) throw new FS.ErrnoError(ERRNO_CODES.ENOENT);
      return {path: path, node: {id: 0, mode: 33206, node_ops: NODERAWFS, path: path}};
    };
    // NODERAWFS's open() asks for the mode of what it has just opened
    var pipeMode = NODEFS.getMode;
    NODEFS.getMode = function(path) { return isPipe(path) ? 33206 : pipeMode(path); };
    var deviceStat = FS.stat;
    FS.stat = function(path, dontFollow) {
      if (isPipe(path)) {
        if (!pipeExists(path)) throw new FS.ErrnoError(ERRNO_CODES.ENOENT);
        return plainFile();
      }
      var name = windowsName(path);
      if (typeof name !== 'string' || name === path || name.slice(0, 4) !== BACKSLASH + BACKSLASH + '.' + BACKSLASH) {
        return deviceStat(path, dontFollow);
      }
      return plainFile();
    };
  }
  // A directory opened by the name of a symbolic link, or of a junction:
  // Emscripten takes the type of what it opens from lstat(), which says that
  // it is a link, and then readdir() finds nothing in it (ENOTDIR).  On Unix
  // a separator at the end of the name avoids it, on Windows it does not
  var openLink = FS.open;
  FS.open = function(path, flags, mode) {
    var stream = openLink(path, flags, mode);
    if (stream.node && FS.isLink(stream.node.mode)) stream.node.mode = FS.stat(path).mode;
    return stream;
  };
  // access() on Unix: the host answers.  Emscripten only looks at the mode
  // that lstat() gives, so any permission bit, whoever it is for, was a yes
  // for everybody (.File~canWrite of /etc/passwd), and of a symbolic link it
  // asked for the link, whose mode has them all, not for what it names.
  // (On Windows the mode comes from the read-only attribute, and stays: the
  // interpreter opens the file instead, SysFileSystemWindowsHost.cpp)
  if (process.platform !== 'win32')
  {
    var linkLookupPath = FS.lookupPath;
    FS.lookupPath = function(path, opts) {
      var lookup = linkLookupPath(path, opts);
      // FS.stat() follows the link: ENOENT if it is broken
      if (opts && opts.follow && FS.isLink(lookup.node.mode)) lookup.node.mode = FS.stat(path).mode;
      return lookup;
    };
    var modePermissions = FS.nodePermissions;
    FS.nodePermissions = function(node, perms) {
      if (typeof node.path !== 'string') return modePermissions(node, perms);
      var mode = 0;
      if (perms.includes('r')) mode |= fs.constants.R_OK;
      if (perms.includes('w')) mode |= fs.constants.W_OK;
      if (perms.includes('x')) mode |= fs.constants.X_OK;
      try { fs.accessSync(node.path, mode); return 0; }
      catch (e) {
        if (e.code === 'EACCES' || !(e.code in ERRNO_CODES)) return 2;   // EACCES
        throw new FS.ErrnoError(ERRNO_CODES[e.code]);                    // EROFS, ELOOP...
      }
    };
  }
  // LINES()/CHARS() on STDIN: SysFile::hasData() asks ioctl(FIONREAD), which
  // Emscripten answers 0 (success) without writing the count, so the caller
  // saw whatever its variable held (LINES() was always 1).  Answer it for the
  // host's fd 0: a regular file, the bytes left; a terminal, 0; any other
  // device (/dev/null, /dev/zero, NUL) does not know the request, as natively,
  // and hasData() then reads a character; a pipe or socket, Node cannot ask
  // without reading, so the bytes are read ahead (this waits for the writer,
  // where native ooRexx would answer 0 if it has not written yet) and served
  // to the next reads.
  var FIONREAD = 0x541B, stdinAhead = null, origIoctl = FS.ioctl, origRead = FS.read;
  function stdinAvailable(stream) {
    if (stdinAhead && stdinAhead.length) return stdinAhead.length;
    var st;
    try { st = fs.fstatSync(0); } catch (e) { return 0; }
    if (st.isFile()) return Math.max(0, st.size - stream.position);
    if (st.isCharacterDevice() && !require('tty').isatty(0)) throw new FS.ErrnoError(ERRNO_CODES.ENOTTY);
    // the mode itself: on Windows isFIFO() is false for a pipe too
    var type = st.mode & 0xF000;
    if (type !== 0x1000 && type !== 0xC000) return 0;       // S_IFIFO, S_IFSOCK
    var buf = Buffer.alloc(65536), n = 0;
    try { n = fs.readSync(0, buf, 0, buf.length, null); }
    catch (e) { if (e.code !== 'EAGAIN' && e.code !== 'EOF') throw e; }
    stdinAhead = buf.subarray(0, n);
    return n;
  }
  FS.ioctl = function(stream, cmd, arg) {
    if (cmd === FIONREAD && stream.nfd === 0) {
      HEAP32[arg >> 2] = stdinAvailable(stream);
      return 0;
    }
    return origIoctl(stream, cmd, arg);
  };
  // On a Windows host SysGetKey() may read one or two characters typed ahead
  // with its key (SysRexxUtilNode.cpp): they are the start of the next line,
  // echoed now, as the console does
  function keysAhead() {
    var keys = globalThis.orxKeysAhead;
    if (!keys || !keys.length || (stdinAhead && stdinAhead.length)) return;
    var line = [];
    while (keys.length) {
      var key = keys.shift();
      if (key === 13) { line.push(13, 10); break; }         // Enter
      if (key === 8 || key === 127) line.pop();             // Backspace
      else line.push(key);
    }
    stdinAhead = Buffer.from(line);
    if (line.length) { try { fs.writeSync(1, stdinAhead); } catch (e) { } }
  }
  FS.read = function(stream, buffer, offset, length, position) {
    if (stream.nfd === 0 && position === undefined) keysAhead();
    if (stream.nfd === 0 && stdinAhead && stdinAhead.length && position === undefined) {
      var n = Math.min(length, stdinAhead.length);
      buffer.set(stdinAhead.subarray(0, n), offset);
      stdinAhead = stdinAhead.subarray(n);
      stream.position += n;
      return n;
    }
    return origRead(stream, buffer, offset, length, position);
  };
}]);
