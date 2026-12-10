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
// --pre-js for the Node command-line build linked with -sNODERAWSOCKETS (real
// TCP/UDP through node:net/node:dgram instead of WebSocket emulation).
// Completes Emscripten 6.0.12's backend where ooRexx needs more:
//  - SO_RCVTIMEO / SO_SNDTIMEO: the backend accepts and drops them, and
//    getsockopt fails with ENOPROTOOPT.  Store them per socket; rxsock's
//    blocking loops (wasmBlockingRetry) honour SO_RCVTIMEO like the kernel.
//    wasm32 musl uses the 64-bit-time options 66/67 (struct timeval =
//    {int64 tv_sec, int32 tv_usec, 4 bytes padding}); the old 20/21 take
//    {long sec, long usec}.
//  - SOL_SOCKET options Node cannot apply (SO_DEBUG, SO_DONTROUTE,
//    SO_OOBINLINE, SO_RCVLOWAT, SO_SNDLOWAT) and SO_REUSEADDR (libuv forces
//    it on at bind; the backend always reports 1): remember the value set and
//    report it back with the Linux defaults, so programs see what they set.
//    Emscripten after 6.0.12 refuses unmodelled options with ENOPROTOOPT in
//    setsockopt too (emscripten-core/emscripten#27921): that is ignored here.
//  - close() of a TCP socket destroys the connection at once, discarding what
//    was written and not sent yet; the kernel sends it and then the FIN.  End
//    the connection instead and destroy it once everything is flushed (not
//    with SO_LINGER on: the backend models that itself).
//  - recv() of a TCP socket returns one chunk as Node received it; the kernel
//    returns everything there is, up to the length asked.  Join the chunks.
Module['preRun'] = (Module['preRun'] || []).concat([function() {
  if (typeof nodeSockOps == 'undefined') return;
  var setsockopt = nodeSockOps.setsockopt, getsockopt = nodeSockOps.getsockopt;
  var SOL_SOCKET = 1;
  var TIMEO = { 20: ['rcvtimeo', 8], 21: ['sndtimeo', 8], 66: ['rcvtimeo', 16], 67: ['sndtimeo', 16] };
  // optname: [default, boolean]
  var STORED = { 1: [0, 1], 2: [0, 1], 5: [0, 1], 10: [0, 1], 18: [1, 0], 19: [1, 0] };
  nodeSockOps.setsockopt = function(sock, level, optname, optval, optlen) {
    var st = level === SOL_SOCKET && STORED[optname];
    if (st) {
      if (optlen < 4) return -28;                        // EINVAL
      var rc = setsockopt.apply(this, arguments);
      if (rc && rc != -50) return rc;                    // -50: ENOPROTOOPT
      var val = HEAP32[optval >> 2];
      sock.opts ||= {};
      (sock.opts.stored ||= {})[optname] = st[1] ? (val ? 1 : 0) : val;
      return 0;
    }
    var t = level === SOL_SOCKET && TIMEO[optname];
    if (!t) return setsockopt.apply(this, arguments);
    if (optlen < t[1]) return -28;                       // EINVAL
    var sec, usec;
    if (t[1] == 16) { sec = Number(HEAP64[optval >> 3]); usec = HEAP32[(optval >> 2) + 2]; }
    else { sec = HEAP32[optval >> 2]; usec = HEAP32[(optval >> 2) + 1]; }
    if (sec < 0 || usec < 0 || usec >= 1000000) return -33;   // EDOM, as Linux
    sock.opts ||= {};
    sock.opts[t[0]] = [sec, usec];
    return 0;
  };
  var SOCK_STREAM = 1, MSG_PEEK = 2;
  var close = nodeSockOps.close, recvmsg = nodeSockOps.recvmsg;
  nodeSockOps.close = function(sock) {
    var conn = sock.connection, linger = sock.opts && sock.opts.linger;
    if (conn && sock.type === SOCK_STREAM && !(linger && linger.onoff)) {
      var destroy = conn.destroy;
      conn.destroy = function() {
        conn.destroy = destroy;
        conn.resume();                                   // what still comes in is dropped
        conn.end(function() { destroy.call(conn); });
        return conn;
      };
      // close() then releases sock.bound as unadopted (sock.connection is
      // null by then), which would cancel the writes still pending: the
      // connection owns that handle and releases it when it is destroyed
      sock.bound = null;
    }
    return close.apply(this, arguments);
  };
  nodeSockOps.recvmsg = function(sock, length, flags) {
    var res = recvmsg.apply(this, arguments);
    if (!res || sock.type !== SOCK_STREAM || (flags & MSG_PEEK)) return res;
    var parts = [res.buffer], n = res.buffer.length;
    while (n < length && sock.recv_queue.length) {
      var more = recvmsg.call(this, sock, length - n, flags);
      if (!more) break;
      parts.push(more.buffer); n += more.buffer.length;
    }
    if (parts.length == 1) return res;
    var buf = new Uint8Array(n), at = 0;
    parts.forEach(function(b) { buf.set(b, at); at += b.length; });
    return { buffer: buf, addr: res.addr, port: res.port };
  };
  nodeSockOps.getsockopt = function(sock, level, optname, optval, optlen) {
    var st = level === SOL_SOCKET && STORED[optname];
    if (st) {
      if (HEAP32[optlen >> 2] < 4) return -28;           // EINVAL
      var stored = sock.opts && sock.opts.stored;
      HEAP32[optval >> 2] = stored && optname in stored ? stored[optname] : st[0];
      HEAP32[optlen >> 2] = 4;
      return 0;
    }
    var t = level === SOL_SOCKET && TIMEO[optname];
    if (!t) return getsockopt.apply(this, arguments);
    if (HEAP32[optlen >> 2] < t[1]) return -28;          // EINVAL
    var v = (sock.opts && sock.opts[t[0]]) || [0, 0];
    if (t[1] == 16) { HEAP64[optval >> 3] = BigInt(v[0]); HEAP32[(optval >> 2) + 2] = v[1]; HEAP32[(optval >> 2) + 3] = 0; }
    else { HEAP32[optval >> 2] = v[0]; HEAP32[(optval >> 2) + 1] = v[1]; }
    HEAP32[optlen >> 2] = t[1];
    return 0;
  };
}]);
