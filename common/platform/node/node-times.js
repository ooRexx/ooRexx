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
// File times for the Node command line (the target rexx_node, which reaches
// the host's files with NODERAWFS): a --js-library that replaces two pieces
// of Emscripten's, so that a file's times go to the host and come back as
// ooRexx gives and takes them, to the microsecond, before 1970 too.
//
// - __syscall_utimensat (utimes(), utimensat()): Emscripten's rounds the
//   nanoseconds down to 10 microseconds and passes Node seconds as a
//   number, which Node takes as "now" when it is negative and libuv
//   truncates to the microsecond below whenever the double falls short.
//   Here the time goes to fs.utimesSync() as a decimal string, which Node
//   takes as it is, negative or not, with 200 ns away from zero so that
//   the truncation keeps the microsecond asked for (towards zero: later
//   before 1970); on a Windows host 200 ns are always added (libuv
//   truncates a FILETIME, counted from 1601: earlier before 1970 too).
// - SYSCALLS.writeStat (stat() and its kind): the nanoseconds come from
//   the milliseconds of Node's fs.Stats, a double whose last digit may fall
//   short, and Math.floor() then loses a microsecond, and before 1970 they
//   come out negative; here the times are written again from the
//   milliseconds plus 200 ns, with nanoseconds that are never negative.
//   On a Windows host Node gives a time before 1970 as 2^32 seconds after
//   it (libuv's seconds are a 32-bit long there, and Node casts them to
//   unsigned long: nodejs/node#66634); such a time, 2^31 seconds or more
//   (no time on Windows can be that late), is taken back 2^32 seconds.
addToLibrary({
  $orxNodeTimes__deps: ['$SYSCALLS'],
  $orxNodeTimes__postset: 'orxNodeTimes();',
  $orxNodeTimes: () => {
    var writeStat = SYSCALLS.writeStat;
    var windows = process.platform === 'win32';
    SYSCALLS.writeStat = (buf, stat) => {
      var rc = writeStat(buf, stat);
      // seconds and nanoseconds from milliseconds, before 1970 too (the
      // nanoseconds are never negative)
      function split(ms) {
        if (windows && ms >= 2 ** 31 * 1000) ms -= 2 ** 32 * 1000;
        var t = ms + 0.0002;
        var sec = Math.floor(t / 1000);
        var nsec = Math.floor((t - sec * 1000) * 1_000_000);
        if (nsec > 999_999_999) { sec++; nsec -= 1_000_000_000; }
        return [sec, nsec];
      }
      var t;
      if (typeof stat.atimeMs == 'number') {
        t = split(stat.atimeMs);
        {{{ makeSetValue('buf', C_STRUCTS.stat.st_atim.tv_sec, 't[0]', 'i64') }}};
        {{{ makeSetValue('buf', C_STRUCTS.stat.st_atim.tv_nsec, 't[1]', SIZE_TYPE) }}};
      }
      if (typeof stat.mtimeMs == 'number') {
        t = split(stat.mtimeMs);
        {{{ makeSetValue('buf', C_STRUCTS.stat.st_mtim.tv_sec, 't[0]', 'i64') }}};
        {{{ makeSetValue('buf', C_STRUCTS.stat.st_mtim.tv_nsec, 't[1]', SIZE_TYPE) }}};
      }
      if (typeof stat.ctimeMs == 'number') {
        t = split(stat.ctimeMs);
        {{{ makeSetValue('buf', C_STRUCTS.stat.st_ctim.tv_sec, 't[0]', 'i64') }}};
        {{{ makeSetValue('buf', C_STRUCTS.stat.st_ctim.tv_nsec, 't[1]', SIZE_TYPE) }}};
      }
      return rc;
    };
  },

  __syscall_utimensat__deps: ['$SYSCALLS', '$FS', '$ERRNO_CODES', '$readI53FromI64', '$orxNodeTimes'],
  // on the main thread, where the file system is, as every syscall
  __syscall_utimensat__proxy: 'sync',
  __syscall_utimensat: (dirfd, path, times, flags) => {
    try {
      var fs = require('node:fs');
      var nofollow = flags & {{{ cDefs.AT_SYMLINK_NOFOLLOW }}};
      var windows = process.platform === 'win32';
      path = SYSCALLS.getStr(path);
      path = SYSCALLS.calculateAt(dirfd, path, true);
      var now = BigInt(Date.now()) * 1000000n;
      // a time in nanoseconds (BigInt), or null for UTIME_OMIT
      function readTimespec(ptr) {
        if (!ptr) return now;
        var nsec = {{{ makeGetValue('ptr', C_STRUCTS.timespec.tv_nsec, 'i32') }}};
        if (nsec == {{{ cDefs.UTIME_NOW }}}) return now;
        if (nsec == {{{ cDefs.UTIME_OMIT }}}) return null;
        var sec = {{{ makeGetValue('ptr', C_STRUCTS.timespec.tv_sec, 'i53') }}};
        return BigInt(sec) * 1000000000n + BigInt(nsec);
      }
      var atime = readTimespec(times);
      var mtime = readTimespec(times ? times + {{{ C_STRUCTS.timespec.__size__ }}} : 0);
      if (atime === null && mtime === null) return 0;
      if (atime === null || mtime === null) {
        var st = nofollow ? fs.lstatSync(path, {bigint: true}) : fs.statSync(path, {bigint: true});
        // a Windows host's time before 1970 back from 2^32 seconds later
        // (as in writeStat)
        function stored(ns) {
          return windows && ns >= 2n ** 31n * 1000000000n ? ns - 2n ** 32n * 1000000000n : ns;
        }
        atime ??= stored(st.atimeNs);
        mtime ??= stored(st.mtimeNs);
      }
      // seconds as a decimal string
      function seconds(ns) {
        ns += ns >= 0n || windows ? 200n : -200n;
        var sign = ns < 0n ? '-' : '';
        if (ns < 0n) ns = -ns;
        return sign + (ns / 1000000000n) + '.' + (ns % 1000000000n).toString().padStart(9, '0');
      }
      (nofollow ? fs.lutimesSync : fs.utimesSync)(path, seconds(atime), seconds(mtime));
      return 0;
    } catch (e) {
      if (e.code && ERRNO_CODES[e.code] !== undefined) return -ERRNO_CODES[e.code];
      if (e.name === 'ErrnoError') return -e.errno;
      throw e;
    }
  },
});
