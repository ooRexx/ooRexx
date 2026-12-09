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
 * Libraries linked into the executable, for the platforms that have no
 * dlopen(): what SysLibrary uses there in its place.
 */

#ifndef SysLibraryHosted_Included
#define SysLibraryHosted_Included

class SysLibraryHosted
{
 public:
    static void *find(const char *name);
    static bool owns(void *handle);
    static void *getProcedure(void *handle, const char *name);
};

#endif
