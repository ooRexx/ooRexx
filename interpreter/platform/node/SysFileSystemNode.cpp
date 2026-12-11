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
 * File names and the end of line under Node: on Windows, a Windows
 * host's.
 */

#include "SysFileSystemHosted.hpp"
#include "SysProcessNode.hpp"
#include "SysWasmHost.hpp"

/**
 * The host's file names (SysFileSystemHosted.hpp).
 */
HostFileNames *orxWasmFileNames()
{
    return nodeWindowsHost() ? windowsHostFileNames() : NULL;
}

/**
 * The host's end of line (SysWasmHost.hpp): a Windows host's is CR LF.
 */
extern "C" const char *orxWasmLineEnd(void)
{
    return nodeWindowsHost() ? "\r\n" : NULL;
}
