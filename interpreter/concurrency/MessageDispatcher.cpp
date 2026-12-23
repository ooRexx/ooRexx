/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 1995, 2004 IBM Corporation. All rights reserved.             */
/* Copyright (c) 2005-2014 Rexx Language Association. All rights reserved.    */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                         */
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

#include "RexxCore.h"
#include "MessageDispatcher.hpp"
#include "ActivityManager.hpp"
#include "DirectoryClass.hpp"
#include "ProtectedObject.hpp"
#include "MessageClass.hpp"
#include "NativeActivation.hpp"
#include "GlobalNames.hpp"


/**
 * Virtual method for handling invocation of a Message object on
 * a new activity.
 */
void MessageDispatcher::run()
{
    // must invoke the message object via the back door.
    message->dispatch();
}


/**
 * Default handler for any error conditions.  This just sets the
 * condition information in the dispatch unit.
 *
 * @param c      The condition information for the error.
 */
void MessageDispatcher::handleError(wholenumber_t r, DirectoryClass *c)
{
    // Displaying the error, or telling the message object about it, runs Rexx
    // code, and an error or a HALT there gets us here again.  Activity::run()
    // has already displayed the new error and removed our activation from the
    // stack, and the message object knows about the first error, so there is
    // nothing left to do for the new one.
    bool alreadyHandled = conditionData != OREF_NULL;

    // use the base error handling and set our return code to the negated error code.
    ActivityDispatcher::handleError(-r, c);
    if (alreadyHandled)
    {
        return;
    }

    // the activity can get a new condition object below
    ProtectedObject p(c);
    // display the error so the user knows something has happened.  This
    // is done before telling the message object: that wakes up whoever
    // waits on it, who can then change the condition object
    try
    {
        activity->error(activation, conditionData);
    }
    catch (ActivityException)
    {
        // we might not have the kernel lock when control returns to here
        if (ActivityManager::currentActivity != activity)
        {
            activity->requestAccess();
        }
        // the message object must learn about its error in any case, or whoever
        // waits on it waits forever
        message->error(c);
        throw;
    }
    // tell the message object about the error
    message->error(c);
}

