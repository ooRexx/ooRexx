/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 1995, 2004 IBM Corporation. All rights reserved.             */
/* Copyright (c) 2005-2026 Rexx Language Association. All rights reserved.    */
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
/******************************************************************************/
/* REXX Kernel                                       ExpressionFunction.hpp   */
/*                                                                            */
/* Primitive Expression Function Class Definitions                            */
/*                                                                            */
/******************************************************************************/
#ifndef Included_RexxExpressionFunction
#define Included_RexxExpressionFunction

#include "Token.hpp"
#include "ExpressionDepth.hpp"


class RexxExpressionFunction : public RexxInternalObject
{
 public:
    void *operator new(size_t, size_t);
    inline void  operator delete(void *) { ; }

    RexxExpressionFunction(RexxString *, size_t, QueueClass *, BuiltinCode);
    inline RexxExpressionFunction(RESTORETYPE restoreType) { ; };

    void live(size_t) override;
    void liveGeneral(MarkReason reason) override;
    void flatten(Envelope *) override;

    RexxObject *evaluate(RexxActivation*, ExpressionStack *) override;

    virtual void resolve(StringTable *);
    // the builtin function this will call, if any, once resolved
    inline size_t resolvedBuiltin() { return target == OREF_NULL ? builtinIndex : NO_BUILTIN; }
    inline size_t getArgumentCount() { return argumentCount; }
    inline uint32_t expressionDepth() { return depth.depth; }

protected:

    RexxString *functionName;            // the name of the function
    RexxInstruction *target;             // internal routine to call
    RoutineClass    *externalTarget;     // a resolved external routine call
    size_t  builtinIndex;                // resolved builtin function index
    ExpressionDepth depth;               // how deep this term is, for stack checks
    size_t  argumentCount;               // count of arguments
    RexxInternalObject *arguments[1];    // argument list
};
#endif
