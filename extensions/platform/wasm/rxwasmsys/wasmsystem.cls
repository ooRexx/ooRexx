/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026      Rexx Language Association. All rights reserved.    */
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
/*----------------------------------------------------------------------------*/
/* wasmsystem.cls: what a WebAssembly build of ooRexx can say about itself    */
/* and about what runs it, common to every host (NODE, BROWSER, JAVA...).     */
/*                                                                            */
/* Every fact is a class method of WasmSystem; the class has no instances.    */
/* A fact the host does not give is the null string.                          */
/*----------------------------------------------------------------------------*/

/** The build and the host of a WebAssembly ooRexx.  Every fact is a class
*   method; the class has no instances, and its <code>new</code> method raises
*   an error, as the RexxInfo class's does.  A fact that the host does not give
*   is the null string: in a browser, <code>runtimeVersion</code> and
*   <code>hostVersion</code> always are.
*/
::class "WasmSystem" public

/** Raises syntax error 93.967: the class has no instances. */
::method new class
  raise syntax 93.967 array(self~id)

/** The toolchain that built this interpreter: <code>Emscripten</code>, ...  */
::method toolchain class
  return WasmSystemInfo("toolchain")

/** The version of the toolchain that built this interpreter. */
::method toolchainVersion class
  return WasmSystemInfo("toolchainVersion")

/** The WebAssembly target of this build: <code>wasm32-emscripten</code>,
*   <code>wasm32-wasip1-threads</code>, ...
*/
::method target class
  return WasmSystemInfo("target")

/** What runs the WebAssembly module: <code>V8</code>, <code>SpiderMonkey</code>,
*   <code>JavaScriptCore</code>, ...; the null string if the host does not say.
*/
::method runtime class
  return WasmSystemInfo("runtime")

/** The version of what runs the WebAssembly module; the null string if the
*   host does not say (in a browser, always).
*/
::method runtimeVersion class
  return WasmSystemInfo("runtimeVersion")

/** The host that runs this interpreter: the first word of PARSE SOURCE
*   (<code>NODE</code>, <code>BROWSER</code>, <code>JAVA</code>...).
*/
::method host class
  parse source host .
  return host

/** The version of the host; the null string if the host does not say (in a
*   browser, always: no answer is both true and the same in every browser).
*/
::method hostVersion class
  return WasmSystemInfo("hostVersion")

::routine WasmSystemInfo external "LIBRARY rxwasmsys WasmSystemInfo"
