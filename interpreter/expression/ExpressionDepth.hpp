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
/* REXX Kernel                                          ExpressionDepth.hpp   */
/*                                                                            */
/* The depth of an expression term, for stack checks while it is evaluated  */
/*                                                                            */
/******************************************************************************/
#ifndef Included_ExpressionDepth
#define Included_ExpressionDepth

class RexxActivation;

/**
 * An expression is evaluated recursively, and its terms (operators,
 * messages, function calls and lists) push no activations while they
 * evaluate their subterms, so a deeply nested expression could run out of
 * stack between two of the interpreter's stack checks, and crash (bug
 * #1247).  Each such term knows its depth: one more than its deepest
 * subterm.  A term that is deeper than some subterm by a multiple of
 * CheckInterval, counted in steps of CheckInterval, checks the stack before
 * it evaluates its subterms; so along any path through an expression there
 * are never more than CheckInterval terms between two checks, and the
 * expressions most programs use (less than CheckInterval deep) never check.
 *
 * The depth and the result are kept in the object header of the term, not
 * in a field of its class: a new field would change the form of the programs
 * compiled by RexxC, which older and newer releases can run (bug #2376).
 * The terms of a program compiled by a release without them never check.
 */
class ExpressionDepth
{
 public:
    // how many levels of terms may be evaluated without a check: a few
    // dozen evaluate() frames fit easily in the error recovery margin
    static const uint32_t CheckInterval = 32;
    // the deepest that the header can tell: deeper terms always check
    static const uint32_t MaxDepth = 65535;

    static inline void check(RexxInternalObject *term, RexxActivation *context)
    {
        if (term->isTermStackChecked())
        {
            checkStackSpace(context);
        }
    }

    static void checkStackSpace(RexxActivation *context);
    static uint32_t of(RexxInternalObject *term);
};


/**
 * Works out a term's ExpressionDepth from its subterms (any of them may be
 * OREF_NULL, or a term that is not an expression term: depth 0).
 */
class ExpressionDepthBuilder
{
 public:
    inline void add(RexxInternalObject *term)
    {
        uint32_t d = ExpressionDepth::of(term);
        if (d > deepest)
        {
            deepest = d;
        }
        if (d > 0 && (shallowest == 0 || d < shallowest))
        {
            shallowest = d;
        }
    }

    inline void add(RexxInternalObject **terms, size_t count)
    {
        for (size_t i = 0; i < count; i++)
        {
            add(terms[i]);
        }
    }

    // remember the result in the term
    inline void setDepth(RexxInternalObject *term)
    {
        uint32_t depth = deepest + 1;
        bool checkStack = shallowest != 0 &&
            depth / ExpressionDepth::CheckInterval > shallowest / ExpressionDepth::CheckInterval;
        if (depth >= ExpressionDepth::MaxDepth)
        {
            depth = ExpressionDepth::MaxDepth;
            checkStack = true;
        }
        term->setTermDepth((uint16_t)depth, checkStack);
    }

 private:
    uint32_t deepest = 0;               // the deepest subterm
    uint32_t shallowest = 0;            // the shallowest subterm that is an expression term
};
#endif
