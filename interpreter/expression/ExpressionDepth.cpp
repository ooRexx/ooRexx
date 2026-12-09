/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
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
/* REXX Kernel                                          ExpressionDepth.cpp   */
/*                                                                            */
/* The depth of an expression term, for stack checks while it is evaluated  */
/*                                                                            */
/******************************************************************************/
#include "RexxCore.h"
#include "RexxActivation.hpp"
#include "Activity.hpp"
#include "ExpressionDepth.hpp"
#include "ExpressionOperator.hpp"
#include "ExpressionMessage.hpp"
#include "ExpressionFunction.hpp"
#include "ExpressionList.hpp"
#include "ExpressionQualifiedFunction.hpp"


/**
 * The depth of a subterm: that of an operator, message, function call
 * (qualified or not) or list term, 0 for anything else (a variable, a
 * literal, OREF_NULL).
 *
 * @param term   The subterm.
 *
 * @return Its depth.
 */
uint32_t ExpressionDepth::of(RexxInternalObject *term)
{
    if (term == OREF_NULL)
    {
        return 0;
    }
    if (term->isObjectType(T_UnaryOperatorTerm) || term->isObjectType(T_BinaryOperatorTerm))
    {
        return ((RexxExpressionOperator *)term)->expressionDepth();
    }
    if (term->isObjectType(T_MessageSendTerm))
    {
        return ((RexxExpressionMessage *)term)->expressionDepth();
    }
    if (term->isObjectType(T_FunctionCallTerm))
    {
        return ((RexxExpressionFunction *)term)->expressionDepth();
    }
    if (term->isObjectType(T_QualifiedFunction))
    {
        return ((QualifiedFunction *)term)->expressionDepth();
    }
    if (term->isObjectType(T_ListTerm))
    {
        return ((RexxExpressionList *)term)->expressionDepth();
    }
    return 0;
}


/**
 * Check the stack space before the subterms of a deep expression are
 * evaluated: raise Error 11 if it is running low.
 *
 * @param context The current execution context.
 */
void ExpressionDepth::checkStackSpace(RexxActivation *context)
{
    context->getActivity()->checkStackSpace();
#if defined(ORX_WASM)
    // these terms push no activations: ask about the host's native stack
    // too (see LanguageParser::parseMessageSubterm())
    context->getActivity()->checkNativeStack();
#endif
}
