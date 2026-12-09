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
 * The native stack of the Emscripten runtime, under Node and in a browser:
 * whether it is running low (the host function orxWasmNativeStackLow(),
 * SysWasmHost.hpp).
 */

#include "SysWasmHost.hpp"
#include <emscripten.h>

/**
 * The native stack probe: a function that calls itself n times through a
 * volatile pointer (so the compiler can neither inline it nor turn the
 * recursion into a loop).  Each level is one wasm frame on the engine's
 * native stack and nothing on the linear-memory stack, so unwinding it with
 * a JS exception (stack overflow) leaves no state behind.
 */
extern "C" EMSCRIPTEN_KEEPALIVE int orxWasmStackProbe(int n);
static int (* volatile wasmStackProbe)(int) = orxWasmStackProbe;
extern "C" EMSCRIPTEN_KEEPALIVE int orxWasmStackProbe(int n)
{
    return n <= 0 ? 0 : wasmStackProbe(n - 1) + 1;
}

/**
 * Return 1 if less than about a quarter of the JS engine's native stack
 * remains on the current thread.  The probe recurses through wasm frames
 * (orxWasmStackProbe), the kind of frame that runs out: engines may limit JS
 * and wasm differently (in Firefox a JS-only probe still succeeds while wasm
 * frames already overflow).  If the probe does not fit, the engine throws
 * (RangeError, InternalError "too much recursion"), which we catch here while
 * there is still room left to raise and handle a proper Rexx error (a SYNTAX
 * trap handler runs at the depth where the error was raised).
 *
 * The probe depth is calibrated once per thread, at the first probe, while
 * the stack is still shallow: a quarter of the deepest recursion that fits
 * then.  So the probe reserves a fixed share of the stack whatever the
 * engine's frame sizes and stack size are.  EM_JS runs on the calling thread,
 * which is the stack we care about.
 */
EM_JS(int, wasmNativeStackLow, (), {
    var fits = function(n) { try { _orxWasmStackProbe(n); return true; } catch (e) { return false; } };
    var depth = globalThis.__orxStackProbeDepth;
    if (!depth)
    {
        var lo = 256, hi = 512;
        while (hi < (1 << 26) && fits(hi)) { lo = hi; hi *= 2; }
        while (hi - lo > 64)
        {
            var mid = (lo + hi) >> 1;
            if (fits(mid)) lo = mid; else hi = mid;
        }
        depth = globalThis.__orxStackProbeDepth = Math.max(64, lo >> 2);
    }
    return fits(depth) ? 0 : 1;
});


/**
 * The host function (SysWasmHost.hpp).  An EM_JS is an import, not a
 * definition, so it cannot be the host function itself.
 */
extern "C" int orxWasmNativeStackLow(void)
{
    return wasmNativeStackLow();
}
