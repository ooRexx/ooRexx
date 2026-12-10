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
/*
 * ooRexx/WASM browser runtime (the target rexx_web): runs on the main runtime
 * thread, which platform/browser/ooRexx-worker.js puts in a dedicated Web Worker.
 *
 *  - standard output and error as raw bytes (Module.orxOut / Module.orxErr,
 *    batched per task), not as lines: a prompt written with CHAROUT must
 *    show before the program waits for input.  Each batch says what the
 *    interpreter was writing ('plain', 'trace' or 'error' for an error
 *    message), as marked by its orxWasmOutputMark() (web-stdin.cpp);
 *  - the producer side of the standard input ring of web-stdin.cpp:
 *    Module.orxStdinWrite(bytes), Module.orxStdinClose(); the program asking
 *    for input calls Module.orxStdinWanted(debug) (set by the worker), debug
 *    being true when the read is interactive trace's (.debugInput);
 *  - ioctl(0, FIONREAD) answers the bytes the program can read without
 *    waiting, so LINES() and CHARS() on STDIN work;
 *  - REXX_PATH points at the preloaded extension classes;
 *  - Atomics.waitAsync is hidden (see below);
 *  - the runtime does not terminate its pthreads when it exits (see below).
 */

// WebKit (Safari 26) sometimes loses an Atomics.waitAsync wakeup.  Emscripten
// uses waitAsync to tell a thread that work was proxied to it, above all the
// interpreter thread's system calls to the main runtime thread (MEMFS lives
// there): a lost wakeup leaves the run hanging for good, in ~5-10% of runs
// (2000 proxied stat() calls from a pthread: 10/100 runs hang in WebKit, none
// in Chromium or Firefox).  Without waitAsync, Emscripten notifies by
// postMessage, as for browsers that lack it; no measurable cost elsewhere.
// Top level, so that it runs in the runtime's worker and in every pthread
// before Emscripten checks for waitAsync.
try { Atomics.waitAsync = undefined; } catch (e) {}

// MEMFS stamps files with Date.now(), whole milliseconds, while the
// interpreter's clock has sub-millisecond resolution (TimeSupport.cpp): a file
// written now would look older than the time it was written at, and
// fractional times set on a file would be cut.  The same wall clock with the
// resolution of performance.now() keeps them in step, as native file systems
// do.  Top level, for the runtime's worker (MEMFS lives there) and pthreads.
try {
  if (typeof performance !== 'undefined' && performance.timeOrigin)
    Date.now = function() { return performance.timeOrigin + performance.now(); };
} catch (e) {}

Module['preRun'] = (Module['preRun'] || []).concat([function() {
  // ---- exit ---------------------------------------------------------------
  // When the program ends, Emscripten terminates the pthread workers
  // (EXIT_RUNTIME), and the page then terminates this worker as soon as it is
  // told.  Chromium loses worker threads when a worker that has just terminated
  // its own workers is itself terminated: they stay in the page's process,
  // with their memory, for good (2-3 per run; after ~190 runs in one page
  // every new run failed for lack of memory, and the page's process could
  // crash).  The pthread workers are this worker's own, so terminating it
  // ends them too: leave them to that.
  PThread.terminateAllThreads = function() {};

  // ---- output -------------------------------------------------------------
  var KINDS = ['plain', 'trace', 'error'];
  function kindNow() {                      // what the interpreter is writing (web-stdin.cpp)
    return KINDS[Atomics.load(HEAP32, (ring + 24) >> 2)] || 'plain';
  }
  function batcher(sink) {
    var buf = [], scheduled = false, kind = 'plain';
    function flush() {
      scheduled = false;
      if (buf.length === 0) return;
      var bytes = new Uint8Array(buf);
      buf = [];
      if (Module[sink]) Module[sink](bytes, kind);
    }
    return {
      put: function(b) {
        var k = kindNow();
        if (k !== kind) { flush(); kind = k; }
        buf.push(b & 255);
        if (buf.length >= 65536) flush();
        else if (!scheduled) { scheduled = true; setTimeout(flush, 0); }
      },
      flush: flush
    };
  }
  var out = batcher('orxOut'), err = batcher('orxErr');
  Module['orxFlush'] = function() { out.flush(); err.flush(); };
  TTY.default_tty_ops.put_char = function(tty, val) { if (val !== null) out.put(val); };
  TTY.default_tty_ops.fsync = function(tty) { out.flush(); };
  TTY.default_tty1_ops.put_char = function(tty, val) { if (val !== null) err.put(val); };
  TTY.default_tty1_ops.fsync = function(tty) { err.flush(); };

  // ---- standard input ring (layout: web-stdin.cpp) -------------------------
  var ring = _orx_wasm_stdin_ring(), size = _orx_wasm_stdin_ring_size();
  var SEQ = ring >> 2, EOF = (ring + 4) >> 2, WAITING = (ring + 8) >> 2,
      HEAD = (ring + 12) >> 2, TAIL = (ring + 16) >> 2, ACTIVE = (ring + 20) >> 2,
      DATA = ring + 32;
  var pending = [], closed = false;        // bytes the ring could not take yet

  function pump() {
    var head = Atomics.load(HEAPU32, HEAD), tail = Atomics.load(HEAPU32, TAIL);
    var room = size - ((head - tail) >>> 0), moved = 0;
    while (pending.length && room > 0) {
      var chunk = pending[0], n = Math.min(chunk.length, room);
      for (var i = 0; i < n; i++) HEAPU8[DATA + ((head + i) >>> 0) % size] = chunk[i];
      head = (head + n) >>> 0;
      room -= n; moved += n;
      if (n === chunk.length) pending.shift(); else pending[0] = chunk.subarray(n);
    }
    if (moved) Atomics.store(HEAPU32, HEAD, head);
    if (closed && pending.length === 0) Atomics.store(HEAP32, EOF, 1);
    if (moved || closed) { Atomics.add(HEAP32, SEQ, 1); Atomics.notify(HEAP32, SEQ); }
  }
  Module['orxStdinWrite'] = function(bytes) {
    if (closed || !bytes.length) return;
    pending.push(bytes);
    pump();
  };
  Module['orxStdinClose'] = function() { closed = true; pump(); };
  Module['orxStdinAvailable'] = function() {
    var n = (Atomics.load(HEAPU32, HEAD) - Atomics.load(HEAPU32, TAIL)) >>> 0;
    for (var i = 0; i < pending.length; i++) n += pending[i].length;
    return n;
  };
  var wanted = Module['orxStdinWanted'];
  Module['orxStdinWanted'] = function() {
    pump();                                 // the ring may have room again
    if (Atomics.load(HEAP32, WAITING) && Atomics.load(HEAPU32, HEAD) === Atomics.load(HEAPU32, TAIL) &&
        !Atomics.load(HEAP32, EOF)) {
      out.flush(); err.flush();
      if (wanted) wanted(Atomics.load(HEAP32, (ring + 28) >> 2) === 1);
    }
  };
  Atomics.store(HEAP32, ACTIVE, 1);

  // LINES()/CHARS() on STDIN: SysFile::hasData() asks ioctl(FIONREAD)
  // (arg is on a pthread stack, possibly above the memory this thread last
  // saw: refresh the views if another thread grew the memory)
  var FIONREAD = 0x541B, origIoctl = FS.ioctl;
  FS.ioctl = function(stream, cmd, arg) {
    if (cmd === FIONREAD && stream.fd === 0) {
      if (HEAP8.buffer !== wasmMemory.buffer) updateMemoryViews();
      HEAP32[arg >> 2] = Module['orxStdinAvailable']();
      return 0;
    }
    return origIoctl(stream, cmd, arg);
  };

  // "file/" names a directory (ooRexx #1940 keeps the slash): as on Unix, a
  // name ending in "/" that is not a directory is ENOTDIR, and creating
  // anything but a directory under such a name is EISDIR.  MEMFS ignores the
  // slash, and would find or create "file".
  var ENOTDIR = 54, EISDIR = 31;
  var trailing = function(path) { return typeof path === 'string' && path.length > 1 && path.charAt(path.length - 1) === '/'; };
  var origLookupPath = FS.lookupPath;
  FS.lookupPath = function(path, opts) {
    var r = origLookupPath(path, opts);
    if (trailing(path) && !(opts && opts.parent) && r.node && !FS.isDir(r.node.mode)) throw new FS.ErrnoError(ENOTDIR);
    return r;
  };
  var origMknod = FS.mknod;
  FS.mknod = function(path, mode, dev) {
    if (trailing(path) && !FS.isDir(mode)) throw new FS.ErrnoError(EISDIR);
    return origMknod(path, mode, dev);
  };

  ENV['REXX_PATH'] = '/usr/lib/ooRexx';     // the preloaded extension classes
  ENV['HOME'] = '/home/rexx';
  if (Module['orxEnv']) for (var k in Module['orxEnv']) ENV[k] = Module['orxEnv'][k];

  // ---- files ----------------------------------------------------------------
  // Module.orxFiles: {path: Uint8Array} written before the program starts;
  // Module.orxCwd: the working directory (created if needed); HOME is
  // created too.
  function mkdirs(dir) {
    var parts = dir.split('/').filter(Boolean), p = '';
    for (var i = 0; i < parts.length; i++) {
      p += '/' + parts[i];
      try { FS.mkdir(p); } catch (e) { /* exists */ }
    }
  }
  var files = Module['orxFiles'] || {};
  for (var path in files) {
    mkdirs(path.slice(0, path.lastIndexOf('/')));
    FS.writeFile(path, files[path]);
  }
  if (ENV['HOME']) mkdirs(ENV['HOME']);    // ~ is a directory, whatever the cwd
  if (Module['orxCwd']) { mkdirs(Module['orxCwd']); FS.chdir(Module['orxCwd']); }

  // Module.orxCollect(dir): {path: Uint8Array} of the regular files under dir
  Module['orxCollect'] = function(dir) {
    var found = {};
    (function walk(d) {
      var names;
      try { names = FS.readdir(d); } catch (e) { return; }
      for (var i = 0; i < names.length; i++) {
        if (names[i] === '.' || names[i] === '..') continue;
        var p = d + '/' + names[i], st = FS.stat(p);
        if (FS.isDir(st.mode)) walk(p);
        else if (FS.isFile(st.mode)) found[p] = FS.readFile(p);
      }
    })(dir.replace(/\/$/, ''));
    return found;
  };

  if (Module['orxReady']) Module['orxReady']();
}]);
