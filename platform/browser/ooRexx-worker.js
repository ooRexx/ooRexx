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
 * ooRexx/WASM: the Web Worker that hosts one run of the interpreter (see
 * ooRexx.js).  The Emscripten main runtime thread lives here, the
 * interpreter on its pthreads (nested workers); terminating this worker
 * stops everything.  The page never blocks.
 *
 * page -> worker: {type:'run', scriptUrl, wasmModule, data, args, files, cwd,
 *                  env, stdin}   (stdin: null = interactive, else Uint8Array
 *                  followed by end of file)
 *                 {type:'stdin', bytes}   {type:'eof'}
 * worker -> page: {type:'out'|'err', bytes, kind}   {type:'input', debug}
 *                 (kind: 'plain' | 'trace' | 'error'; debug: a read of
 *                 .debugInput, i.e. interactive trace)
 *                 {type:'exit', rc, files}   {type:'error', message}
 */
'use strict';
let M = null, queued = [], cwd = '/';

function post(msg, transfer) { self.postMessage(msg, transfer || []); }

function feed(msg) {
  if (!M || !M.orxStdinWrite) { queued.push(msg); return; }
  if (msg.type === 'stdin') M.orxStdinWrite(msg.bytes);
  else M.orxStdinClose();
}

function finish(rc) {
  let files = {};
  try { if (M && M.orxFlush) M.orxFlush(); } catch (e) {}
  try { files = M.orxCollect(cwd); } catch (e) {}
  const transfer = Object.values(files).map((b) => b.buffer);
  post({ type: 'exit', rc, files }, transfer);
}

self.onmessage = (ev) => {
  const msg = ev.data;
  if (msg.type === 'stdin' || msg.type === 'eof') { feed(msg); return; }
  if (msg.type !== 'run' || M) return;
  cwd = msg.cwd || '/';
  importScripts(msg.scriptUrl);
  const base = msg.scriptUrl.slice(0, msg.scriptUrl.lastIndexOf('/') + 1);
  const textBytes = (s) => new TextEncoder().encode(s + '\n');
  const cfg = {
    arguments: msg.args || [],
    orxFiles: msg.files || {},
    orxCwd: cwd,
    orxEnv: msg.env || {},
    mainScriptUrlOrBlob: msg.scriptUrl,
    locateFile: (p) => base + p,
    instantiateWasm(imports, receive) {
      WebAssembly.instantiate(msg.wasmModule, imports).then((inst) => receive(inst, msg.wasmModule),
        (e) => post({ type: 'error', message: 'instantiate: ' + describe(e) }));
      return {};
    },
    getPreloadedPackage: () => msg.data,
    orxOut: (b, kind) => post({ type: 'out', bytes: b, kind }, [b.buffer]),
    orxErr: (b, kind) => post({ type: 'err', bytes: b, kind }, [b.buffer]),
    orxStdinWanted: (debug) => post({ type: 'input', debug: !!debug }),
    print: (s) => post({ type: 'err', bytes: textBytes(s) }),
    printErr: (s) => post({ type: 'err', bytes: textBytes(s) }),
    orxReady: () => {
      // called by web-pre.js once the stdin ring is ready
      const q = queued; queued = [];
      if (msg.stdin) { M.orxStdinWrite(msg.stdin); M.orxStdinClose(); }
      for (const m of q) feed(m);
    },
    onExit: (rc) => finish(rc),
    onAbort: (what) => post({ type: 'error', message: 'abort: ' + what }),
  };
  M = cfg;
  createOoRexx(cfg).catch((e) => {
    if (e && e.name === 'ExitStatus') return;
    post({ type: 'error', message: describe(e) });
  });
};

// an exception as text: name, message and stack (Safari's stack has neither
// the name nor the message), and what to do when the memory for the run could
// not be created (the browser's budget for WebAssembly memories is used up)
function describe(e) {
  if (!(e instanceof Error)) return String(e);
  const head = e.name + ': ' + e.message;
  const stack = String(e.stack || '');
  let text = stack.startsWith(head) ? stack : stack ? head + '\n' + stack : head;
  if (e instanceof RangeError && /\bMemory\b/.test(stack + ' ' + e.message)) {
    text = 'The browser could not reserve the memory for this run (' + head + ').\n' +
      'It may still hold the memory of earlier runs: reload the page, and if that does not\n' +
      'help, close the browser and open it again.\n\n' + text;
  }
  return text;
}
