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

/* What oorexxapi.h declares, used from C: this file must stay a C file.      */

#include <oorexxapi.h>

/* a method that has its receiver as an argument */
RexxMethod1(RexxObjectPtr, header_oself, OSELF, self)
{
    return self;
}

/* a value descriptor that is set and read with the macros */
RexxRoutine1(int, header_set_value, int, number)
{
    ValueDescriptor value;
    SET_REXX_VALUE(value, int, number);
    return value.type == REXX_VALUE_int ? GET_REXX_VALUE(value, int) : -1;
}

/* the lowest ssize_t value */
RexxRoutine0(logical_t, header_ssize_min)
{
    return SSIZE_MIN < 0 && SSIZE_MIN + 1 == -SSIZE_MAX;
}

RexxRoutineEntry orxheader_routines[] =
{
    REXX_TYPED_ROUTINE(header_set_value, header_set_value),
    REXX_TYPED_ROUTINE(header_ssize_min, header_ssize_min),
    REXX_LAST_ROUTINE()
};

RexxMethodEntry orxheader_methods[] =
{
    REXX_METHOD(header_oself, header_oself),
    REXX_LAST_METHOD()
};

RexxPackageEntry orxheader_package_entry =
{
    STANDARD_PACKAGE_HEADER
    REXX_INTERPRETER_5_0_0,              /* anything after 5.0.0 will work     */
    "orxheader",                         /* name of the package                */
    "1.0",                               /* package information                */
    NULL,                                /* no load/unload functions           */
    NULL,
    orxheader_routines,                  /* the exported routines              */
    orxheader_methods                    /* the exported methods               */
};

/* package loading stub. */
OOREXX_GET_PACKAGE(orxheader);
