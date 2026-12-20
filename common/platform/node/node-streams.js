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

// Streams that cannot seek, for the Node command line (the target
// rexx_node, which reaches the host's files with NODERAWFS): a
// --js-library, included by -sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE.
//
// NODERAWFS (Emscripten 6.0.12, libnoderawfs.js) opens every file as a
// seekable stream (only a terminal is not), and reads and writes a seekable
// stream at its position: fs.readSync(fd, ..., position), a pread().  A
// FIFO, a socket or a character device cannot seek, and Node answers
// ESPIPE, so that nothing is read (CHARS and LINES on a FIFO, bug #2223's
// tests).  Here FS.open marks such a stream as not seekable, and Node then
// reads and writes it where it is.  The type is looked up in the mode:
// Node's isFIFO() and isSocket() are always false on Windows.
//
// On Windows the mode of a pipe is its type alone, with no permissions, and
// a stream that nobody can read never has data: LINES and CHARS of a named
// pipe (\\.\pipe\...) were always 0, although LINEIN read it.  Here FS.fstat
// gives a pipe (or a socket) with no permissions its user's, as Unix does.
//
// NODERAWFS's open also cuts each part of a name at 255 characters, the
// parts split at '/' only: on Windows a name written with '\' is then one
// part, and one longer than 255 characters is cut and not found (a directory
// deeper than that cannot be listed: SysFileTree's long paths).  Here such a
// name reaches it with '/', which Node turns back into '\' (path.resolve,
// \\?\ names too).  This FS.open is the innermost (node-pre.js's, for a
// Windows host's names, wraps it), so it sees the names as they go to Node.
//
// NODERAWFS puts its FS.open in place when the module loads (its
// __postset), in an order with this library's that is not fixed: the
// wrapping is done before main() (addOnPreRun), when it is there.
addToLibrary({
  $orxNodeStreams__deps: ['$FS', '$NODERAWFS', '$addOnPreRun'],
  $orxNodeStreams__postset: 'addOnPreRun(orxNodeStreams);',
  $orxNodeStreams: () => {
    var open = FS.open;
    var fstat = FS.fstat;
    var windows = process.platform === 'win32';
    var backslash = String.fromCharCode(92);
    var isPipe = (mode) => (mode & 0xF000) === 0x1000 || (mode & 0xF000) === 0xC000;  // S_IFIFO, S_IFSOCK
    FS.fstat = (...args) => {
      var st = fstat(...args);
      if (windows && isPipe(st.mode) && (st.mode & 0x1FF) === 0)
      {
        st.mode |= 0x180;                                // 0600
      }
      return st;
    };
    FS.open = (...args) => {
      if (windows && typeof args[0] === 'string' && args[0].indexOf(backslash) >= 0)
      {
        args[0] = args[0].split(backslash).join('/');
      }
      var stream = open(...args);
      if (stream && stream.nfd !== undefined && stream.seekable)
      {
        try
        {
          var st = require('fs').fstatSync(stream.nfd);
          if (isPipe(st.mode) || st.isCharacterDevice())
          {
            stream.seekable = false;
          }
        }
        catch (e)
        {
        }
      }
      return stream;
    };
  },
});
