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
 * What the Emscripten runtime gives its platforms (Node and the browsers).
 */

#ifndef SysProcessEmscripten_Included
#define SysProcessEmscripten_Included

extern "C"
{
// the directory of the loaded rexx.js under Node (with a trailing slash) into
// buf; 0 if there is none (a browser) or it does not fit
int wasmScriptDirectory(char *buf, int size);
}

#endif
