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
 * File names on the platforms that run inside a host; see
 * SysFileSystemHosted.hpp.
 */

#include "RexxCore.h"
#include "SysFileSystemHosted.hpp"
#include "SysFileSystem.hpp"

/**
 * The host's file names, if they are not Unix names: asked once.
 *
 * @return The names, or NULL.
 */
HostFileNames *hostFileNames()
{
    static HostFileNames *names = orxWasmFileNames != NULL ? orxWasmFileNames() : NULL;
    return names;
}


// The directory delimiter of the names the interpreter gives: the host's,
// if its file names are its own.
char SysFileSystem::PathDelimiter = hostFileNames() != NULL ? *hostFileNames()->separator() : '/';
