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
  var orxSignals = { SIGINT: 2, SIGTERM: 15, SIGHUP: 1 };
  var orxOnSignal = function(name) {
    if (typeof _orxWasmSignal === 'function' && runtimeInitialized)
    {
      _orxWasmSignal(orxSignals[name]);
      return;
    }
    for (var s in orxSignals) process.removeAllListeners(s);
    process.kill(process.pid, name);
  };
  for (var s in orxSignals) process.on(s, orxOnSignal);
}

Module['preRun'] = (Module['preRun'] || []).concat([function() {
  // the host environment is the environment of the Rexx process
  for (var k in process.env) ENV[k] = process.env[k];
  // LINES()/CHARS() on STDIN: SysFile::hasData() asks ioctl(FIONREAD), which
  // Emscripten answers 0 (success) without writing the count, so the caller
  // saw whatever its variable held (LINES() was always 1).  Answer it for the
  // host's fd 0: a regular file, the bytes left; a terminal, /dev/null or any
  // other device, 0; a pipe or socket, Node cannot ask without reading, so
  // the bytes are read ahead (this waits for the writer, where native ooRexx
  // would answer 0 if it has not written yet) and served to the next reads.
  var FIONREAD = 0x541B, stdinAhead = null, origIoctl = FS.ioctl, origRead = FS.read;
  function stdinAvailable(stream) {
    if (stdinAhead && stdinAhead.length) return stdinAhead.length;
    var st;
    try { st = fs.fstatSync(0); } catch (e) { return 0; }
    if (st.isFile()) return Math.max(0, st.size - stream.position);
    if (!st.isFIFO() && !st.isSocket()) return 0;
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
  FS.read = function(stream, buffer, offset, length, position) {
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
