/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 1995, 2004 IBM Corporation. All rights reserved.             */
/* Copyright (c) 2005-2019 Rexx Language Association. All rights reserved.    */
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
/*****************************************************************************/
/* REXX Windows Support                                                      */
/*                                                                           */
/* Process control for Windows systems                                       */
/*                                                                           */
/*****************************************************************************/

#ifndef SysProcess_DEFINED
#define SysProcess_DEFINED

#include <sys/types.h>
#include <unistd.h>
#include <stdlib.h>

enum
{
    MAX_USERID_LENGTH = 256    // maximum length for a user name
};

class SysProcess
{
 public:
     static void getUserID(char *buffer);
     static inline int getPid()
     {
         return (int)getpid();
     }
     static const char* getExecutableFullPath();
     // errno as the host OS numbers it (the WASM build uses WASI numbers
     // internally; Rexx programs see the Linux values); identity elsewhere
#if defined(ORX_WASM)
     static int hostErrno(int e);    // (SysProcessHosted.cpp, platform/hosted)
     static int localErrno(int e);   // the reverse, e.g. for strerror()
     static const char* hostLibraryLocation();
     // realpath() as the host does it (malloc'ed, NULL on failure)
     static char *realPath(const char *name);
#else
     static inline int hostErrno(int e) { return e; }
     static inline int localErrno(int e) { return e; }
     static inline char *realPath(const char *name) { return realpath(name, NULL); }
#endif
     static const char* getLibraryLocation();
     static void beep(int frequency, int duration);

 protected:
     static bool playSpeaker(int frequency, int duration);


     static const char* executableFullPath;
     static const char* libraryLocation;
};
#endif

