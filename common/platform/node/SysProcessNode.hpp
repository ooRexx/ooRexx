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
 * Node as the host of the Emscripten runtime: what its platform code shares.
 */

#ifndef SysProcessNode_Included
#define SysProcessNode_Included

// true when running under Node on Windows (SysProcessNode.cpp)
bool nodeWindowsHost();

#endif
