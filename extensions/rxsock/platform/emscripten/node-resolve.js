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
addToLibrary({
  /*
   * Real name resolution for the Node command line with real sockets
   * (-sNODERAWSOCKETS, see common/platform/node/node-sockets-pre.js).
   * gethostbyname() still uses Emscripten's fake DNS there
   * (emscripten-core/emscripten#27887): it would hand out 172.29.x.y
   * addresses that node:net cannot use, never fails and knows no reverse
   * names.  Used by rxsock instead of gethostbyname, gethostbyaddr and
   * gethostname (wasmGetHostByName etc. in RxSockEmscripten.cpp).
   *   mode 0: arg = host name   -> "name\naddr\naddr..." (IPv4, dns.lookup:
   *                                /etc/hosts + resolver, like getaddrinfo)
   *   mode 1: arg = IPv4 string -> "name\naddr"  (dns.lookupService: getnameinfo)
   *   mode 2: (no arg)          -> "hostname"    (os.hostname)
   *   mode 3: (no arg)          -> "addr"        first non-loopback IPv4
   *                                interface address (wasmGetHostId)
   * Returns the length written to out (NUL-terminated, truncated to outLen),
   * -1 if the name/address is unknown, -2 if not available here (browser,
   * WebSocket sockets): the caller then uses the libc function.
   * Proxied to the main thread and asynchronous there (__async): the calling
   * pthread blocks until the promise settles, the main event loop keeps
   * running.  Only called from pthreads (the interpreter runs on one).
   */
  orxNodeResolve__deps: ['$UTF8ToString', '$stringToUTF8'],
  orxNodeResolve__proxy: 'sync',
  orxNodeResolve__async: true,
  orxNodeResolve: (mode, arg, out, outLen) => {
    if (!ENVIRONMENT_IS_NODE || typeof nodeSockOps == 'undefined') return Promise.resolve(-2);
    var req = process.getBuiltinModule || require;
    var dns = req('dns');
    var put = (text) => { stringToUTF8(text, out, outLen); return Math.min(text.length, outLen - 1); };
    if (mode == 2) return Promise.resolve(put(req('os').hostname()));
    if (mode == 3) {
      var ifs = req('os').networkInterfaces();
      for (var n in ifs) for (var i of ifs[n]) {
        if (i.family == 'IPv4' && !i.internal) return Promise.resolve(put(i.address));
      }
      return Promise.resolve(-1);
    }
    var name = UTF8ToString(arg);
    return new Promise((resolve) => {
      if (mode == 0) {
        dns.lookup(name, { family: 4, all: true }, (err, addrs) => {
          if (err || !addrs.length) resolve(-1);
          else resolve(put([name].concat(addrs.map((a) => a.address)).join('\n')));
        });
      } else {
        dns.lookupService(name, 0, (err, host) => {
          if (err || !host) resolve(-1);
          else resolve(put(host + '\n' + name));
        });
      }
    });
  },
});
