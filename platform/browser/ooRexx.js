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
 * ooRexx/WASM in the browser: the page-side API.
 *
 *   <script src="ooRexx.js"></script>
 *   const rexx = await ooRexx.load();            // fetch + compile once
 *   const run = rexx.run({
 *     args: ['prog.rex'], files: {'/home/rexx/prog.rex': source},
 *     onOut: (text) => ..., onErr: (text) => ..., onInput: () => ...,
 *   });
 *   run.write('a line\n'); run.close();           // interactive stdin
 *   run.stop();                                    // terminate the run
 *   const {rc, files, stopped, ms} = await run.done;
 *
 * Each run gets a fresh interpreter in its own Web Worker (ooRexx-worker.js),
 * so runs are isolated and stop() always works, even in an endless loop.
 * The wasm module is compiled once and the preloaded file package (rexx.img
 * and the extension classes) fetched once, then handed to every run.
 *
 * Needs a cross-origin isolated page (COOP: same-origin, COEP: require-corp)
 * for SharedArrayBuffer: the interpreter uses threads.
 *
 * run() options:
 *   args   program arguments, as on the command line (default [])
 *   files  {path: string | Uint8Array} written before the run (strings as UTF-8)
 *   cwd    working directory (default '/home/rexx'); the files under it are
 *          returned in done.files
 *   env    environment variables
 *   stdin  undefined: interactive (write/close, onInput when the program
 *          waits); a string or Uint8Array: the whole standard input
 *   onOut, onErr   (text, kind) => void, decoded as UTF-8 as it arrives;
 *                  kind is what the interpreter was writing: 'trace' (trace
 *                  lines, and the traceback of an error), 'error' (an error
 *                  message) or 'plain' (anything else).  Trace and error
 *                  messages go where .traceOutput sends them: .error, so
 *                  onErr, unless the program redirects it.
 *   onInput        ({debug}) => void, the program is waiting for standard
 *                  input; debug is true when it is interactive trace reading
 *                  (.debugInput) rather than the program
 *                  Without onOut / onErr, that stream's lines go to the
 *                  JavaScript console (console.log / console.error).
 *   prefixes       mark what comes from Rexx, as BSF4ooRexx does for Rexx
 *                  run from Java: every line written starts with
 *                  'REXXout>' (standard output), 'REXXerr>' (standard error,
 *                  error messages) or 'REXXtrc>' (trace output), and when the
 *                  program waits for input 'REXXin?>' ('REXXdbgIn?>' for
 *                  interactive trace) is written to the output.  true: on;
 *                  false: off; an object changes the strings, {out, err,
 *                  trace, input, debugInput} (a missing one: the default, ''
 *                  or null: none).  Default: on for a stream that goes to
 *                  the console, off for one the page receives (onOut, onErr)
 */
(function (global) {
  'use strict';
  const here = (global.document && document.currentScript && document.currentScript.src) || '';

  // prefixes: BSF4ooRexx's (BSF.CLS, bsf.redirectTo), the same in every bridge
  const PREFIXES = { out: 'REXXout>', err: 'REXXerr>', trace: 'REXXtrc>', input: 'REXXin?>', debugInput: 'REXXdbgIn?>' };
  function prefixStrings(option, onConsole) {
    const on = option === undefined ? onConsole : !!option;
    if (!on) return null;
    const p = Object.assign({}, PREFIXES);
    if (option && typeof option === 'object') {
      for (const k of Object.keys(PREFIXES)) if (k in option) p[k] = option[k] || '';
    }
    return p;
  }
  // a stream sink: text -> the page's callback, or whole lines -> the console;
  // with prefixes, each line starts with the one for its kind of output
  function sink(callback, log, prefixes, plainKey) {
    let atStart = true, line = '';
    const emit = callback || ((text) => {
      line += text;
      let i;
      while ((i = line.indexOf('\n')) >= 0) { log(line.slice(0, i)); line = line.slice(i + 1); }
    });
    return {
      write(text, kind) {
        if (!text) return;
        if (prefixes) {
          const p = prefixes[kind === 'trace' ? 'trace' : kind === 'error' ? 'err' : plainKey];
          let out = '';
          for (const piece of text.split(/(?<=\n)/)) {
            if (atStart && p) out += p;
            out += piece;
            atStart = piece.endsWith('\n');
          }
          text = out;
        }
        emit(text, kind || 'plain');
      },
      prompt(text) { if (text) { emit(text, 'plain'); atStart = true; } },
      flush() { if (!callback && line) { log(line); line = ''; } },
    };
  }

  class ooRexx {
    static async load(base) {
      base = new URL(base || here.slice(0, here.lastIndexOf('/') + 1) || './', global.location.href).href;
      if (!global.crossOriginIsolated) {
        throw new Error('ooRexx/WASM needs a cross-origin isolated page ' +
          '(Cross-Origin-Opener-Policy: same-origin, Cross-Origin-Embedder-Policy: require-corp)');
      }
      const wasmP = WebAssembly.compileStreaming(fetch(base + 'rexx.wasm'));
      const dataP = fetch(base + 'rexx.data').then((r) => {
        if (!r.ok) throw new Error('rexx.data: HTTP ' + r.status);
        return r.arrayBuffer();
      });
      const [wasmModule, data] = await Promise.all([wasmP, dataP]);
      return new ooRexx(base, wasmModule, data);
    }

    constructor(base, wasmModule, data) {
      this.base = base;
      this.wasmModule = wasmModule;
      this.data = data;
    }

    run(opts = {}) {
      const enc = new TextEncoder();
      const bytes = (v) => (typeof v === 'string' ? enc.encode(v) : v);
      const cwd = opts.cwd || '/home/rexx';
      const files = {};
      for (const [p, v] of Object.entries(opts.files || {})) files[p] = bytes(v);
      const outDec = new TextDecoder('utf-8'), errDec = new TextDecoder('utf-8');
      const out = sink(opts.onOut, (l) => console.log(l), prefixStrings(opts.prefixes, !opts.onOut), 'out');
      const errs = sink(opts.onErr, (l) => console.error(l), prefixStrings(opts.prefixes, !opts.onErr), 'err');
      const prompts = prefixStrings(opts.prefixes, !opts.onOut);
      const worker = new Worker(this.base + 'ooRexx-worker.js', { name: 'ooRexx-host' });
      const t0 = performance.now();
      let settle, finished = false;
      const done = new Promise((resolve) => { settle = resolve; });
      const end = (result, exited) => {
        if (finished) return;
        finished = true;
        out.write(outDec.decode(), 'plain'); errs.write(errDec.decode(), 'plain');
        out.flush(); errs.flush();
        // a run that exited by itself: its runtime is gone, nothing runs any
        // more; terminating the worker a moment later lets Chromium finish
        // tearing down the worker's own threads first (see common/platform/browser/web-pre.js)
        if (exited) setTimeout(() => worker.terminate(), 50);
        else worker.terminate();
        result.ms = performance.now() - t0;
        settle(result);
      };
      worker.onmessage = (ev) => {
        if (finished) return;
        const m = ev.data;
        switch (m.type) {
          case 'out': out.write(outDec.decode(m.bytes, { stream: true }), m.kind); break;
          case 'err': errs.write(errDec.decode(m.bytes, { stream: true }), m.kind); break;
          case 'input':
            if (prompts) out.prompt(m.debug ? prompts.debugInput : prompts.input);
            if (opts.onInput) opts.onInput({ debug: !!m.debug });
            break;
          case 'exit': end({ rc: m.rc, files: m.files, stopped: false }, true); break;
          case 'error': end({ rc: null, files: {}, stopped: false, error: m.message }); break;
        }
      };
      worker.onerror = (e) => end({ rc: null, files: {}, stopped: false, error: e.message || 'worker error' });
      worker.postMessage({
        type: 'run', scriptUrl: this.base + 'rexx.js', wasmModule: this.wasmModule,
        data: this.data.slice(0), args: opts.args || [], files, cwd, env: opts.env || {},
        stdin: opts.stdin === undefined || opts.stdin === null ? null : bytes(opts.stdin),
      });
      return {
        done,
        write(text) { if (!finished) worker.postMessage({ type: 'stdin', bytes: bytes(text) }); },
        close() { if (!finished) worker.postMessage({ type: 'eof' }); },
        stop() { end({ rc: null, files: {}, stopped: true }); },
        get running() { return !finished; },
      };
    }
  }

  global.ooRexx = ooRexx;
})(typeof self !== 'undefined' ? self : this);
