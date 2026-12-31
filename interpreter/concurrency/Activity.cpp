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
/* REXX Kernel                                                                */
/*                                                                            */
/* Primitive Activity Class                                                   */
/*                                                                            */
/* NOTE:  activities are an execution time only object.  They are never       */
/*        flattened or saved in the image, and hence will never be in old     */
/*        space.  Because of this, activities "cheat" and do not use          */
/*        OrefSet to assign values to get better performance.  Care must be   */
/*        used to maintain this situation.                                    */
/*                                                                            */
/******************************************************************************/
#include "RexxCore.h"
#include "StringClass.hpp"
#include "Activity.hpp"
#include "RexxActivation.hpp"
#include "NativeActivation.hpp"
#include "MessageClass.hpp"
#include "ArrayClass.hpp"
#include "TableClass.hpp"
#include "DirectoryClass.hpp"
#include "VariableDictionary.hpp"
#include "RexxCode.hpp"
#include "RexxInstruction.hpp"
#include "RexxMemory.hpp"
#include "VariableDictionary.hpp"
#include "ProtectedObject.hpp"
#include "PointerClass.hpp"
#include "InterpreterInstance.hpp"
#include "ActivityDispatcher.hpp"
#include "MessageDispatcher.hpp"
#include "ConditionTrappingDispatcher.hpp"
#include "Interpreter.hpp"
#include "PackageClass.hpp"
#include "LibraryPackage.hpp"
#include "SystemInterpreter.hpp"
#include "ActivationFrame.hpp"
#include "StackFrameClass.hpp"
#include "GlobalProtectedObject.hpp"
#include "MethodArguments.hpp"
#include "MutableBufferClass.hpp"
#include "SysProcess.hpp"
#include "MutexSemaphore.hpp"
#include "IdentityTableClass.hpp"

#include "StringTableClass.hpp"

#include <stdio.h>
#include <time.h>
#include <atomic>
#include <unordered_map>
#if defined(ORX_WASM)
#include "SysWasmHost.hpp"
#include "OutputMarkHosted.hpp"
#endif


const size_t ACT_STACK_SIZE = 20;


/**
 * Allocate storage for a new activity object.
 *
 * @param size   The size to allocate.
 *
 * @return Storate for an activity object.
 */
void *Activity::operator new(size_t size)
{
   return new_object(size, T_Activity);
}


static std::atomic<uint32_t> counter(0); // to generate idntfr for concurrency trace information
static std::unordered_map<thread_id_t, uint32_t> threadIDs; // to associate idntfr to system threads

uint32_t Activity::getIdntfr()
{
    thread_id_t threadID = currentThread.getThreadID();
    if (threadIDs.find(threadID) == threadIDs.end()) threadIDs[threadID] = ++counter;
    return threadIDs[threadID];
}


/**
 * Normal garbage collection live marking
 *
 * @param liveMark The current live mark.
 */
void Activity::live(size_t liveMark)
{
    memory_mark(instance);
    memory_mark(oldActivity);
    memory_mark(currentExit);
    memory_mark(nestedActivity);
    memory_mark(activations);
    memory_mark(topStackFrame);
    memory_mark(currentRexxFrame);
    memory_mark(conditionobj);
    memory_mark(requiresTable);
    memory_mark(waitingObject);
    memory_mark(dispatchMessage);
    memory_mark(haltRequestDescription);
    memory_mark(haltInUninitsDescription);
    memory_mark(heldMutexes);
    memory_mark(spawnerStackFrameInfo);

    // have the frame stack do its own marking.
    frameStack.live(liveMark);
    // mark any protected objects we've been watching over

    ProtectedBase *p = protectedObjects;
    while (p != NULL)
    {
        p->mark(liveMark);
        p = p->next;
    }
}


/**
 * Generalized object marking.
 *
 * @param reason The reason for this live marking operation.
 */
void Activity::liveGeneral(MarkReason reason)
{
    memory_mark_general(instance);
    memory_mark_general(oldActivity);
    memory_mark_general(currentExit);
    memory_mark_general(nestedActivity);
    memory_mark_general(activations);
    memory_mark_general(topStackFrame);
    memory_mark_general(currentRexxFrame);
    memory_mark_general(conditionobj);
    memory_mark_general(requiresTable);
    memory_mark_general(waitingObject);
    memory_mark_general(dispatchMessage);
    memory_mark_general(haltRequestDescription);
    memory_mark_general(haltInUninitsDescription);
    memory_mark_general(heldMutexes);
    memory_mark_general(spawnerStackFrameInfo);

    /* have the frame stack do its own marking. */
    frameStack.liveGeneral(reason);

    ProtectedBase *p = protectedObjects;
    while (p != NULL)
    {
        p->markGeneral(reason);
        p = p->next;
    }
}


/**
 * The main entry point for spawned activities.
 */
void Activity::runThread()
{
    // establish the stack base pointer for control stack full detection.
    // the stack base is the lowest address of the stack. The stack grows from the
    // highest address downward. When it hits the line in the sand we've drawn,
    // we raise a control stack full error.
    stackLimit = currentThread.getStackBase() + errorRecoveryStack;
#if defined(ORX_WASM)
    wasmProbedDepth = 0;
#endif

    for (;;)
    {
        // save the actitivation level in case there's an error unwind for an unhandled
        // exception;
        size_t activityLevel = 0;
        // the thread might have terminated for a control stack issue
        // so make sure checking is turned back on before trying to run
        // anything
        stackcheck = true;

        try
        {
            // wait for permission to run, then figure out what action
            // we've been asked to take.
            waitForRunPermission();
            // told to exit.  Most likely we were in the thread pool
            // and the interpreer is shutting down
            if (exit)
            {
                break;
            }

            // we need to have the kernel lock before we can really start working
            requestAccess();
            activityLevel = getActivationLevel();

            // if we have a dispatch message set, send it send message to kick everything off
            if (dispatchMessage != OREF_NULL)
            {
                MessageDispatcher dispatcher(dispatchMessage);
                run(dispatcher);
            }
            else
            {

                // this is a reply message start, just dispatch the Rexx code
                topStackFrame->dispatch();
            }
        }
        catch (ActivityException)    // we've had a termination event, raise an error
        {
            // it's possible that we might not have the kernel lock when
            // control returns to here.  Make sure we have it.
            if (ActivityManager::currentActivity != this)
            {
                requestAccess();
            }
            // process any error, including notifiying any listeners that this occurred.
            error();
        }

        // make sure we get restored to the same base activation level.
        restoreActivationLevel(activityLevel);

        // this is a good place for checking if there are pending uninit objects.
        memoryObject.checkUninitQueue();

        // cast off any items related to our initial dispatch.
        dispatchMessage = OREF_NULL;

        // no longer an active activity
        deactivate();

        // make sure we clean up any mutexes we hold
        cleanupMutexes();

        // reset our semaphores
        runSem.reset();
        guardSem.reset();
        reserveSem.reset();

        // try to pool this.  If the ActivityManager doesn't take it,
        // we go into termination mode
        if (!instance->poolActivity(this))
        {
            releaseAccess();
            break;
        }
        // release the kernel lock and go wait for more work
        releaseAccess();
    }
    // tell the activity manager we're going away
    ActivityManager::activityEnded(this);
}


/**
 * Do cleanup of activity resources when an activity is completely
 * shutdown and discarded.
 */
void Activity::cleanupActivityResources()
{
    // close our semaphores and destroy the thread.
    runSem.close();
    guardSem.close();
    reserveSem.close();
    currentThread.close();
    // make sure any mutexes we are holding get released
    cleanupMutexes();

    // if this was the root activity for an interpreter instance or an
    // activity created for an attach thread, the root activation could be
    // holding references to any objects that have been returned by API
    // calls to that context. Make sure those are cleared out so that
    // the objects are no longer anchored
    clearLocalReferences();
}


/**
 * Clear any local references held by the root member of the
 * activation stack.
 */
void Activity::clearLocalReferences()
{
    getApiContext()->clearLocalReferences();
}


/**
 * We're leaving the current thread.  So we need to deactivate
 * this.
 */
void Activity::exitCurrentThread(bool dispatch)
{
    // deactivate the nesting level
    deactivate();
    // if we're inactive, try to run any pending uninits
    if (isInactive())
    {
        memoryObject.checkUninitQueue();
    }
    // this activity owned the kernel semaphore before entering here...release it
    // now.
    releaseAccess(dispatch);
}


/**
 * Enter the current thread for an API call.
 */
void Activity::enterCurrentThread()
{
    // the activity already existed for this thread, we're reentering,
    // so get the interpreter lock.
    requestApiAccess();
    activate();        // let the activity know it's in use, potentially nested
}


/**
 * Initialize an Activity object.
 *
 * @param createThread
 *               Indicates whether we're going to be running on the
 *               current thread, or creating a new thread.
 */
Activity::Activity(GlobalProtectedObject &p, bool createThread)
{
    // we need to protect this from garbage collection while constructing.
    // unfortunately, we can't use ProtectedObject because that requires an
    // active activity, which we can't guarantee at this point.
    p = this;

    // globally clear the object because we could be reusing the
    // object storage
    clearObject();
    // we need a stack that activations can use
    activations = new_internalstack(ACT_STACK_SIZE);
    // The framestack creates space for expression stacks and local variable tables
    frameStack.init();
    // an activity has a couple of semaphores it uses to synchronize execution.
    runSem.create();
    guardSem.create();
    reserveSem.create();
    activationStackSize = ACT_STACK_SIZE;
    // stack checking is enabled by default
    stackcheck = true;
    // the activity keeps a pointer to a set of numeric settings that
    // it can swap to global settings when it becomes the
    // active activity.
    numericSettings = Numerics::getDefaultSettings();
    // generate a fresh random seed number
    generateRandomNumberSeed();

    // when loading requires, we need to keep track of which ones are
    // being activively loaded on this thread to sort out reference cycles.
    requiresTable = new_string_table();
    // create a stack frame for this running context
    createNewActivationStack();

    // if we have been asked to create a new thread, we create the
    // system thread instance here
    if (createThread)
    {
        // we need to make sure this is cleared, since we use this
        // to wait for dispatch at thread start up.
        runSem.reset();
        // we need to enter this thread already marked as active, otherwise
        // the main thread might shut us down before we get a chance to perform
        // whatever function we're getting asked to run.
        activate();

        // we create the new thread with the same size stack as the parent thread
        currentThread.create(this, currentThread.getStackSize());
    }
    // we are creating an activity that represents the thread
    // we're currently executing on.
    else
    {
        // run on the current thread
        currentThread.useCurrentThread();
        // reset the stack base for this thread.
        // establish the stack base pointer for control stack full detection.
        stackLimit = currentThread.getStackBase() + errorRecoveryStack;
#if defined(ORX_WASM)
    wasmProbedDepth = 0;
#endif
    }
}


/**
 * Initialize an Activity object that's being recycled for
 * another use.
 */
void Activity::reset()
{
    // we are going to redispatch a thread, so we need to mark this as
    // active now to prevent this from getting terminated before it has a
    // chance to run
    activate();
}


/**
 * Create a new activity for processing a method reply
 * instruction.
 *
 * @return The newly created activity.
 */
Activity* Activity::spawnReply()
{
    // recreate a new activiy in the same instance
    return instance->spawnActivity(this);
}


/**
 * Generate a fresh random number seed.
 */
void Activity::generateRandomNumberSeed()
{
    // we use our own random number generator, but it's perfectly
    // to use the C library one to generate a random initial seed.
    randomSeed = 0;
    // rand uses a static seed, so we have to set a
    // reasonably random starting seed.  Using both the time and
    // clock makes things a little more random, and the process
    // id and thread id lessens the chance that we get a repeat.
    // The sum is done unsigned: in an int, time() plus clock() overflows
    // after a few minutes of CPU time (undefined behaviour).
    srand((unsigned int)((uintptr_t)time(NULL) + (uintptr_t)clock() + (uintptr_t)SysProcess::getPid() + (uintptr_t)currentThread.getThreadID()));

    // the random number implementations vary on how large the
    // values are, but the are guaranteed to be at least 16-bit
    // quanties.  We'll compose the inital seed by shifting and xoring
    // 4 values generated by rand().
    for (size_t i = 0; i < 4; i++)
    {
        randomSeed = randomSeed << 16 ^ rand();
    }
}


/**
 * Get a new random seed value for a new activation.
 *
 * @return A random seed value.  Each call will return a unique value.
 */
uint64_t Activity::getRandomSeed()
{
    // randomize this a little from the last version to knock things
    // off sequence.
    randomSeed = randomSeed << 16 ^ rand();
    return randomSeed;
}


/**
 * Force error termination on an activity, returning the resulting
 * REXX error code.
 *
 * @return The resulting Rexx error code.
 */
wholenumber_t Activity::error()
{
    // unwind to a base activation
    while (!topStackFrame->isStackBase())
    {
        // pop and terminate te frame
        popStackFrame(topStackFrame);
    }
    // go display
    return displayCondition(conditionobj);
}


/**
 * Force error termination on an activity, returning the resulting
 * REXX error code.
 *
 * @param activation The activation raising the error.
 * @param errorInfo  The directory containing the error condition information.
 *
 * @return The Rexx error code.
 */
wholenumber_t Activity::error(ActivationBase *activation, DirectoryClass *errorInfo)
{
    // if not passed an explicit error object, use whatever we have in our
    // local holder.
    if (errorInfo == OREF_NULL)
    {
        errorInfo = conditionobj;
    }

    // unwind to a base activation.  The activation may have been removed from
    // the stack already, so never go beyond the stack base
    while (topStackFrame != activation && !topStackFrame->isStackBase())
    {
        // if we're not to the stack very base of the stack, terminate the frame
        popStackFrame(topStackFrame);
    }

    // go display
    return displayCondition(errorInfo);
}


/**
 * Display error information and traceback lines for a
 * Syntax condition.
 *
 * @param errorInfo The condition object with the error information
 *
 * @return The major error code for the syntax error, if this is
 *         indeed a syntax conditon.
 */
wholenumber_t Activity::displayCondition(DirectoryClass *errorInfo)
{
    // no condition object?  This is a nop
    if (errorInfo == OREF_NULL)
    {
        return 0;   // no error condition to return
    }

    // a thrown condition that nothing has caught is error 4.1 (RFE #31)
    Protected<DirectoryClass> uncaught = uncaughtThrown(errorInfo);
    errorInfo = uncaught;

    RexxString *condition = (RexxString *)errorInfo->get(GlobalNames::CONDITION);
    // we only display syntax conditions
    if (condition == OREF_NULL || !condition->isEqual(GlobalNames::SYNTAX))
    {
        return 0;   // no error condition to return
    }
    // display the information
    display(errorInfo);

    // set the default return code value in case we don't have a
    // good one in the condition object.
    wholenumber_t rc = Error_Interpretation / 1000;
    // try to convert.  Leaves unchanged if not value
    errorInfo->get(GlobalNames::RC)->numberValue(rc);
    return rc;
}


/**
 * Extract an error number from a syntax condition object.
 *
 * @param conditionObject
 *               The condition object for the extract.
 *
 * @return The RC value associated with the condition.
 */
wholenumber_t Activity::errorNumber(DirectoryClass *conditionObject)
{
    wholenumber_t rc = Error_Interpretation / 1000;
    if (conditionObject != OREF_NULL)
    {
        RexxString *condition = (RexxString *)conditionObject->get(GlobalNames::CONDITION);
        // a thrown condition that nothing has caught is error 4.1 (RFE #31)
        if (condition != OREF_NULL && !condition->strCompare(GlobalNames::SYNTAX) && isThrown(condition, conditionObject))
        {
            return Error_Program_interrupted / 1000;
        }
        // try to convert.  Leaves unchanged if not value
        RexxObject *rcValue = (RexxObject *)conditionObject->get(GlobalNames::RC);
        if (rcValue != OREF_NULL)
        {
            rcValue->numberValue(rc);
        }
    }
    return rc;
}


/**
 * Test if a condition propagates as an error does: a SYNTAX error,
 * or a condition thrown by THROW (RFE #31).  Such a condition goes
 * from caller to caller until it is caught, CALL ON does not trap
 * it, and a message object or native code that receives it keeps it.
 *
 * @param condition The condition name.
 * @param conditionObj
 *                  The condition object (can be null).
 *
 * @return true if it propagates as an error.
 */
bool Activity::isThrown(RexxString *condition, DirectoryClass *conditionObj)
{
    if (condition->strCompare(GlobalNames::SYNTAX))
    {
        return true;
    }
    return conditionObj != OREF_NULL && conditionObj->get(GlobalNames::THROWN) == TheTrueObject;
}


/**
 * The error a thrown condition that nothing has caught becomes at
 * the base of a program or a thread: 4.1, "Program interrupted with
 * condition condition.", or 4.901, "Program interrupted with condition
 * condition: description.", when its DESCRIPTION is a String that is
 * not null, with the location and traceback of the thrown condition
 * (RFE #31).
 *
 * @param conditionObj
 *               The condition object.
 *
 * @return The condition object to display: the same one for anything
 *         that is not a thrown condition other than SYNTAX.
 */
DirectoryClass *Activity::uncaughtThrown(DirectoryClass *conditionObj)
{
    RexxString *condition = (RexxString *)conditionObj->get(GlobalNames::CONDITION);
    if (condition == OREF_NULL || !isString(condition) || condition->strCompare(GlobalNames::SYNTAX) || !isThrown(condition, conditionObj))
    {
        return conditionObj;
    }
    // with a description, 4.901 says it.  A description that is not a String
    // is left out: its string value could raise a condition of its own here
    RexxObject *description = (RexxObject *)conditionObj->get(GlobalNames::DESCRIPTION);
    Protected<DirectoryClass> error;
    if (description != OREF_NULL && isString(description) && ((RexxString *)description)->getLength() > 0)
    {
        error = createExceptionObject(Error_Program_interrupted_condition_description, OREF_NULL, new_array(condition, description), OREF_NULL);
    }
    else
    {
        error = createExceptionObject(Error_Program_interrupted_condition, OREF_NULL, new_array(condition), OREF_NULL);
    }
    // where it was thrown, not where it is displayed
    RexxInternalObject *items[] = { GlobalNames::TRACEBACK, GlobalNames::STACKFRAMES, GlobalNames::POSITION, GlobalNames::PROGRAM, GlobalNames::PACKAGE_REF };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++)
    {
        RexxInternalObject *value = conditionObj->get((RexxString *)items[i]);
        if (value != OREF_NULL)
        {
            error->put(value, (RexxString *)items[i]);
        }
        else
        {
            error->remove((RexxString *)items[i]);
        }
    }
    error->put(TheTrueObject, GlobalNames::PROPAGATED);
    return error;
}


/**
 * Check for ::OPTIONS condition SYNTAX overrides for a condition
 * about to be raised.  If the current Rexx frame's package has
 * the option for this condition, a SYNTAX error is raised instead
 * and this does not return.
 *
 * @param condition  The condition name.
 * @param description
 *                   The description value.
 * @param result     The condition result info.
 */
void Activity::checkConditionSyntaxOptions(RexxString *condition, RexxObject *description, RexxObject *result)
{
    RexxActivation *activation = getCurrentRexxFrame();
    // an active CATCH clause for the condition wins over the option, which
    // applies again once the block has ended (RFE #31)
    if (activation != OREF_NULL && !activation->catches(condition))
    {
        if (activation->isErrorSyntaxEnabled() && condition->strCompare(GlobalNames::ERRORNAME))
        {
            reportException(Error_Execution_error_syntax, description, result);
        }
        else if (activation->isFailureSyntaxEnabled() && condition->strCompare(GlobalNames::FAILURE))
        {
            reportException(Error_Execution_failure_syntax, description, result);
        }
        else if (activation->isLostdigitsSyntaxEnabled() && condition->strCompare(GlobalNames::LOSTDIGITS))
        {
            reportException(Error_Execution_lostdigits_syntax, description);
        }
        else if (activation->isNostringSyntaxEnabled() && condition->strCompare(GlobalNames::NOSTRING))
        {
            reportException(Error_Execution_nostring_syntax, description);
        }
        else if (activation->isNotreadySyntaxEnabled() && condition->strCompare(GlobalNames::NOTREADY))
        {
            reportException(Error_Execution_notready_syntax, description);
        }
    }
}


/**
 * Raise a condition, with potential trapping.
 * Also checks for potential ::OPTIONS condition overrides.
 *
 * @param condition  The condition name.
 * @param rc         The rc value
 * @param description
 *                   The description value.
 * @param additional the exception additional information.
 * @param result     The condition result info.
 *
 * @return true if this was trapped via CALL ON, false for untrapped
 *         conditions.
 */
bool Activity::raiseCondition(RexxString *condition, RexxObject *rc, RexxObject *description, RexxObject *additional, RexxObject *result)
{
    // if we have ::OPTIONS condition SYNTAX set on the package, we
    // raise a SYNTAX error instead of raising the condition
    checkConditionSyntaxOptions(condition, description, result);

    // check the context first to see if this will be trapped.  Creating
    // the condition object is pretty expensive, so we want to avoid
    // creating this if we'll just end up throwing it away.
    if (!checkCondition(condition))
    {
        return false;
    }

    // just create a condition object and process the traps.  Nothing else
    // refers to it until a trap puts it in its queue of pending conditions
    Protected<DirectoryClass> conditionObj = createConditionObject(condition, rc, description, additional, result);
    return raiseCondition(conditionObj);
}


/**
 * Test if a condition will be trapped before creating a
 * condition object for it.
 *
 * @param condition
 *               The name of the condition being raised
 *
 * @return true if this will be trapped, false otherwise.
 */
bool Activity::checkCondition(RexxString *condition)
{
    // unwind the stack frame calling trap until we reach the first real Rexx activation
    for (ActivationBase *activation = getTopStackFrame();
         !activation->isStackBase();
         activation = activation->getPreviousStackFrame())
    {
        // see if there is an activation interested in trapping this.
        if (activation->willTrap(condition))
        {
            return true;
        }

        // for a normal condition, we stop checking at the first Rexx activation.
        if (isOfClass(Activation, activation))
        {
            return false;
        }
    }

    // reached the bottom of the stack and nothing handled this
    return false;
}


/**
 * Process condition trapping for a condition or syntax
 * error.
 *
 * @param conditionObj
 *               The condition object that describes the condition.
 *
 * @return true if this was trapped, false otherwise.  If trapped
 *         via a SIGNAL ON, this will NOT return to here.
 */
bool Activity::raiseCondition(DirectoryClass *conditionObj)
{
    // the condition has not been handled yet.
    bool handled = false;
    RexxString *condition = (RexxString *)conditionObj->get(GlobalNames::CONDITION);

    // unwind the stack frame calling trap until we reach the first real Rexx activation
    for (ActivationBase *activation = getTopStackFrame();
         !activation->isStackBase();
         activation = activation->getPreviousStackFrame())
    {
        // see if there is an activation interested in trapping this.
        handled = activation->trap(condition, conditionObj);
        // for a normal condition, we stop checking at the first Rexx activation.
        if (handled || isOfClass(Activation, activation))
        {
            break;
        }
    }

    // Control will not return here if the condition was trapped via
    // SIGNAL ON SYNTAX.  For CALL ON conditions, handled will be
    // true if a trap is pending.

    return handled;
}


/**
 * Convert a SYNTAX error code in "nn.nnn" form to an error number
 * (the same rules as Interpreter::messageNumber(), but without
 * raising an error).
 *
 * @param code   The error code string.
 * @param number The error number (major * 1000 + minor).
 *
 * @return true if the code is valid, false otherwise.
 */
static bool validErrorCode(RexxString *code, wholenumber_t &number)
{
    const char *data = code->getStringData();
    size_t length = code->getLength();
    const char *decimalPoint = (const char *)memchr(data, '.', length);
    size_t majorLength = decimalPoint == NULL ? length : decimalPoint - data;

    wholenumber_t primary;
    if (!new_string(data, majorLength)->numberValue(primary) || primary < 1 || primary >= 100)
    {
        return false;
    }

    wholenumber_t secondary = 0;
    if (decimalPoint != NULL)
    {
        if (!new_string(decimalPoint + 1, length - majorLength - 1)->numberValue(secondary) || secondary < 0 || secondary >= 1000)
        {
            return false;
        }
    }
    number = primary * 1000 + secondary;
    return true;
}


/**
 * Raise a condition described by an existing condition object,
 * for the RaiseConditionObject() and ThrowObject() APIs.  A copy of
 * the object is raised, with everything it holds (RC, DESCRIPTION,
 * ADDITIONAL, RESULT...), as the condition it describes: a SYNTAX
 * error is raised as an error; any other condition, if it is raised,
 * as RaiseCondition() raises it, after the ::OPTIONS condition SYNTAX
 * checks, and if it is thrown, as Throw() throws it, but left pending
 * until the native code returns (RFE #31).
 *
 * @param source The condition object.
 * @param mode   CONDITION_RAISE (RaiseConditionObject()): THROWN is set
 *               .false, and the condition is raised one level, as RAISE
 *               does.  CONDITION_THROW (ThrowObject()): THROWN is set
 *               .true, and the condition is thrown, as THROW does.
 *               CONDITION_AS_IS (the interpreter raising again a
 *               condition it got): thrown if its THROWN is .true, and
 *               raised otherwise, with THROWN .false.
 */
void Activity::raiseConditionObject(DirectoryClass *source, ConditionObjectMode mode)
{
    RexxInternalObject *name = source->get(GlobalNames::CONDITION);
    if (name == OREF_NULL || !isString(name))
    {
        reportException(Error_Incorrect_method_condition_object_entry, GlobalNames::CONDITION, "a string");
    }
    Protected<RexxString> condition = ((RexxString *)name)->upper();

    // we raise a copy, so the caller's object is left as it is
    Protected<DirectoryClass> conditionObj = (DirectoryClass *)source->copy();
    conditionObj->put(condition, GlobalNames::CONDITION);

    // every condition object has a THROWN entry, .true or .false (an object
    // built by hand may have none)
    bool thrown = mode == CONDITION_THROW || (mode == CONDITION_AS_IS && conditionObj->get(GlobalNames::THROWN) == TheTrueObject);
    conditionObj->put(thrown ? TheTrueObject : TheFalseObject, GlobalNames::THROWN);

    RexxObject *description = (RexxObject *)conditionObj->get(GlobalNames::DESCRIPTION);
    RexxObject *result = (RexxObject *)conditionObj->get(GlobalNames::RESULT);
    if (description == OREF_NULL)
    {
        conditionObj->put(GlobalNames::NULLSTRING, GlobalNames::DESCRIPTION);
    }

    // a condition object built by hand may not have its location information
    RexxInternalObject *traceback = conditionObj->get(GlobalNames::TRACEBACK);
    RexxInternalObject *stackFrames = conditionObj->get(GlobalNames::STACKFRAMES);
    if (traceback == OREF_NULL || !isOfClass(List, traceback) || stackFrames == OREF_NULL || !isOfClass(List, stackFrames))
    {
        generateProgramInformation(conditionObj);
    }

    if (condition->strCompare(GlobalNames::SYNTAX))
    {
        completeSyntaxCondition(conditionObj);
        conditionObj->put(TheFalseObject, GlobalNames::PROPAGATED);

        // and raise it as an error raised from native code (see raiseException())
        if (!raiseCondition(conditionObj))
        {
            conditionObj->put(TheTrueObject, GlobalNames::PROPAGATED);
            raisePropagate(conditionObj);
        }
        return;
    }

    // ::OPTIONS condition SYNTAX applies as for RaiseCondition(), and not
    // to a thrown condition, as for THROW
    if (!thrown)
    {
        checkConditionSyntaxOptions(condition, description, result);
    }
    conditionObj->put(TheFalseObject, GlobalNames::PROPAGATED);
    // a thrown condition is kept by the native activation, as an error is,
    // and thrown again when the native code returns (see
    // NativeActivation::checkConditions())
    raiseCondition(conditionObj);
}


/**
 * Check the CODE and ADDITIONAL of a SYNTAX condition object and
 * set its RC, ERRORTEXT and MESSAGE from them, as
 * createExceptionObject() does.  The object may have been built or
 * changed by Rexx code: the argument of RaiseConditionObject(), or
 * the condition object of a message object, which ~result raises
 * again.
 *
 * @param conditionObj The condition object.
 */
void Activity::completeSyntaxCondition(DirectoryClass *conditionObj)
{
    RexxInternalObject *code = conditionObj->get(GlobalNames::CODE);
    wholenumber_t errcode;
    if (code == OREF_NULL || !isString(code) || !validErrorCode((RexxString *)code, errcode))
    {
        reportException(Error_Incorrect_method_condition_object_entry, GlobalNames::CODE, "a valid error number for a SYNTAX condition");
    }
    RexxInternalObject *additional = conditionObj->get(GlobalNames::ADDITIONAL);
    if (additional == OREF_NULL)
    {
        additional = new_array((size_t)0);
        conditionObj->put(additional, GlobalNames::ADDITIONAL);
    }
    else if (!isArray(additional))
    {
        reportException(Error_Incorrect_method_condition_object_entry, GlobalNames::ADDITIONAL, "an array for a SYNTAX condition");
    }

    wholenumber_t primary = (errcode / 1000) * 1000;
    RexxString *errortext = Interpreter::getMessageText(primary);
    if (errortext == OREF_NULL)
    {
        reportException(Error_Execution_error_condition, (RexxObject *)code);
    }
    conditionObj->put(new_integer(primary / 1000), GlobalNames::RC);
    conditionObj->put(errortext, GlobalNames::ERRORTEXT);
    if (primary != errcode)
    {
        conditionObj->put(buildMessage(errcode, (ArrayClass *)additional), GlobalNames::MESSAGE);
    }
    else
    {
        conditionObj->put(TheNilObject, GlobalNames::MESSAGE);
    }
}


/**
 * Create a condition object from the provided information.
 *
 * @param condition  The name of the raised condition.
 * @param rc         The rc value (can be null)
 * @param description
 *                   The description string.
 * @param additional Additional information.
 * @param result     result information.
 *
 * @return The constructed condition object (a directory).
 */
DirectoryClass* Activity::createConditionObject(RexxString *condition, RexxObject *rc, RexxObject *description, RexxObject *additional, RexxObject *result)
{
    // condition objects are directories
    DirectoryClass *conditionObj = new_directory();
    ProtectedObject p(conditionObj);
    // fill in the provided pieces
    conditionObj->put(condition, GlobalNames::CONDITION);
    conditionObj->put(description == OREF_NULL ? GlobalNames::NULLSTRING : description, GlobalNames::DESCRIPTION);
    conditionObj->put(TheFalseObject, GlobalNames::PROPAGATED);
    // raised, not thrown (RFE #31)
    conditionObj->put(TheFalseObject, GlobalNames::THROWN);

    // the remainders don't have defaults, so only add the items if provided.
    if (rc != OREF_NULL)
    {
        conditionObj->put(rc, GlobalNames::RC);
    }
    if (additional != OREF_NULL)
    {
        conditionObj->put(additional, GlobalNames::ADDITIONAL);
    }
    if (result != OREF_NULL)
    {
        conditionObj->put(result, GlobalNames::RESULT);
    }

    // add in all location-specific information
    generateProgramInformation(conditionObj);
    return conditionObj;
}


/**
 * Simple raise a specific error number function.
 *
 * @param errcode
 */
void Activity::reportAnException(RexxErrorCodes errcode)
{
    raiseException(errcode, OREF_NULL, OREF_NULL, OREF_NULL);
}


/**
 * Raise an error with a single object substitution in the
 * message.
 *
 * @param errcode The error code.
 * @param substitution1
 *                The substitution value.
 */
void Activity::reportAnException(RexxErrorCodes errcode, RexxObject *substitution1)
{
    raiseException(errcode, OREF_NULL, new_array(substitution1), OREF_NULL);
}


/**
 * Raise an error with two object substitutions in the message.
 *
 * @param errcode The error code.
 * @param substitution1
 *                The substitution value.
 * @param substitution2
 *                Another substitution value.
 */
void Activity::reportAnException(RexxErrorCodes errcode, RexxObject *substitution1, RexxObject *substitution2)
{
    raiseException(errcode, OREF_NULL, new_array(substitution1, substitution2), OREF_NULL);
}


/**
 * Raise an error with three object substitutions in the
 * message.
 *
 * @param errcode The error code.
 * @param substitution1
 *                The substitution value.
 * @param substitution2
 *                Another substitution value.
 */
void Activity::reportAnException(RexxErrorCodes errcode, RexxObject *substitution1, RexxObject *substitution2, RexxObject *substitution3)
{
    raiseException(errcode, OREF_NULL, new_array(substitution1, substitution2, substitution3), OREF_NULL);
}


/**
 * Raise an error with four object substitutions in the message.
 *
 * @param errcode The error code.
 * @param substitution1
 *                The substitution value.
 * @param substitution2
 *                Another substitution value.
 */
void Activity::reportAnException(RexxErrorCodes errcode, RexxObject *substitution1, RexxObject *substitution2,
                                 RexxObject *substitution3, RexxObject *substitution4)
{
    raiseException(errcode, OREF_NULL, new_array(substitution1, substitution2, substitution3, substitution4), OREF_NULL);
}


/**
 * Raise an error with four object substitutions in the message.
 *
 * @param errcode The error code.
 * @param substitution1
 *                The substitution value.
 * @param substitution2
 *                Another substitution value.
 */
void Activity::reportAnException(RexxErrorCodes errcode, const char *substitution1, RexxObject *substitution2,
                                 const char *substitution3, RexxObject *substitution4)
{
    raiseException(errcode, OREF_NULL, new_array(new_string(substitution1), substitution2, new_string(substitution3), substitution4), OREF_NULL);
}
void Activity::reportAnException(RexxErrorCodes errcode, const char *string)
{
    reportAnException(errcode, new_string(string));
}


/**
 * Raise an error using aASCII-A string as a substitutions
 * parameters
 *
 * @param errcode The error code.
 * @param string  The substitution value.
 */
void Activity::reportAnException(RexxErrorCodes errcode, const char *string1, const char *string2)
{
    reportAnException(errcode, new_string(string1), new_string(string2));
}


void Activity::reportAnException(RexxErrorCodes errcode, const char *string, wholenumber_t  integer)
{

    reportAnException(errcode, new_string(string), new_integer(integer));
}


void Activity::reportAnException(RexxErrorCodes errcode, const char *string, wholenumber_t integer, RexxObject   *obj)
{
    reportAnException(errcode, new_string(string), new_integer(integer), obj);
}


void Activity::reportAnException(RexxErrorCodes errcode, const char *string, RexxObject *obj, wholenumber_t integer)
{
    reportAnException(errcode, new_string(string), obj, new_integer(integer));
}


void Activity::reportAnException(RexxErrorCodes errcode, RexxObject *obj, wholenumber_t integer)
{
    reportAnException(errcode, obj, new_integer(integer));
}


void Activity::reportAnException(RexxErrorCodes errcode, RexxObject *obj, const char *string)
{
    reportAnException(errcode, obj, new_string(string));
}


void Activity::reportAnException(RexxErrorCodes errcode, const char *string, RexxObject *obj)
{
    reportAnException(errcode, new_string(string), obj);
}


void Activity::reportAnException(RexxErrorCodes errcode, wholenumber_t  integer)
{
    reportAnException(errcode, new_integer(integer));
}

void Activity::reportAnException(RexxErrorCodes errcode, wholenumber_t  integer, wholenumber_t  integer2)
{
    reportAnException(errcode, new_integer(integer), new_integer(integer2));
}


void Activity::reportAnException(RexxErrorCodes errcode, wholenumber_t  a1, RexxObject *a2)
{
    reportAnException(errcode, new_integer(a1), a2);
}


/**
 * Raise an exception on the current activity.
 *
 * @param errcode    The syntax error code.
 * @param description
 *                   The associated description string.
 * @param additional The message substitution parameters.
 * @param result     The message result.
 */
void Activity::raiseException(RexxErrorCodes errcode, RexxString *description, ArrayClass *additional, RexxObject *result, DirectoryClass *location)
{
    ProtectedObject keepLocation(location);
    // an out of memory error needs some memory itself: give back the space
    // that is kept aside for it, no matter which allocation has failed
    if (errcode == Error_System_resources)
    {
        memoryObject.releaseRecoverySpace();
    }
    // during error processing, we need to request the string value of message
    // substitution objects.  It is possible that the string process will also
    // cause a syntax error, resulting in a recursion loop.  We snip that off here,
    // by disallowing a nested error condition.
    if (requestingString)
    {
        throw RecursiveStringError;
    }

    // get the top-most stack frame and also the top Rexx frame
    ActivationBase *topFrame = getTopStackFrame();
    RexxActivation *activation = getCurrentRexxFrame();

    // create an exception object.  This must be done before the forwarded
    // frames are removed below: their activations stay linked in the
    // activation frames (their run() has not returned yet), which the
    // exception object is built from, but once removed from the stack they
    // are no longer marked, and a garbage collection while the object is
    // being built would reclaim them.
    //
    // If the recovery space is not enough for an out of memory error, the same
    // error would be raised again, for the same reason, until the stack
    // overflows, so this is the end.
    if (errcode == Error_System_resources && raisingResources)
    {
        Interpreter::logicError("Unrecoverable out of memory error");
    }
    {
        // creating the object can raise a different error, which leaves
        // from here with a C++ exception: the flag must be restored then too
        class RaisingResources
        {
         public:
            RaisingResources(bool &f, bool raising) : flag(f), saved(f) { flag = flag || raising; }
            ~RaisingResources() { flag = saved; }
         private:
            bool &flag;
            bool saved;
        } raising(raisingResources, errcode == Error_System_resources);

        conditionobj = createExceptionObject(errcode, description, additional, result);
    }
    // the error of a RAISE that comes after FINALLY clauses of callers have
    // run: its location is that of the RAISE, taken before the frames
    // that ran it ended (see currentLocation())
    if (location != OREF_NULL)
    {
        RexxInternalObject *items[] = { GlobalNames::TRACEBACK, GlobalNames::STACKFRAMES, GlobalNames::POSITION, GlobalNames::PROGRAM, GlobalNames::PACKAGE_REF };
        for (RexxInternalObject *item : items)
        {
            RexxString *name = (RexxString *)item;
            RexxInternalObject *value = location->get(name);
            if (value != OREF_NULL)
            {
                conditionobj->put(value, name);
            }
            else
            {
                conditionobj->remove(name);
            }
        }
    }

    // terminating a frame closes its streams, which can run Rexx code.  A
    // condition there replaces conditionobj, or clears it once it has been
    // trapped, so keep the one we are raising
    Protected<DirectoryClass> exobj = conditionobj;

    // if we're raised within a real Rexx context, we need to deal with forwarded
    // frames
    if (topFrame == activation)
    {
        // unwind the stack until we find a frame that is not forwarded
        while (activation != OREF_NULL && activation->isForwarded())
        {
            // terminate and remove this stack frame
            popStackFrame(activation);
            // grab the new current frame
            activation = getCurrentRexxFrame();
        }
    }
    else
    {
        activation = NULL;      // raised from a native context, don't add to stack trace
    }

    // and go raise as a condition
    if (!raiseCondition(exobj))
    {
        // we're raising a syntax error and this was not trapped by the
        // top condition.  We start propagating this condition until we either
        // find a frame that traps this or we run out of frames.
        // fill in the propagation status
        exobj->put(TheTrueObject, GlobalNames::PROPAGATED);
        // if we have an Rexx context to work with, unwind to that point,
        if (activation != OREF_NULL)
        {
            // unwind the frame to this point
            unwindToFrame(activation);
            popStackFrame(activation);     // remove it from the stack
        }
        // go propagate
        raisePropagate(exobj);
    }
}


/**
 * Create a new error exception object for a SYNTAX error
 *
 * @param errcode    The error code to raise.
 * @param description
 *                   The description string.
 * @param additional Message substitution information.
 * @param result     The result object.
 *
 * @return The created exception dictionary.
 */
DirectoryClass* Activity::createExceptionObject(RexxErrorCodes errcode,
                                                RexxString *description, ArrayClass *additional, RexxObject *result)
{
    // build an exception object for the SYNTAX error
    DirectoryClass *exobj = (DirectoryClass *)new_directory();
    // this is the anchor for anything else
    ProtectedObject p(exobj);

    // error codes are handled as a composite number.  The lowest 3 digits
    // are th minor code.  The major code is above that.
    wholenumber_t primary = (errcode / 1000) * 1000;

    char work[32];

    // get a version of the error code formatted in "dot" format.
    snprintf(work, sizeof(work), "%d.%1zd", errcode / 1000, errcode - primary);
    RexxString *code = new_string(work);
    exobj->put(code, GlobalNames::CODE);

    // now the primary code goes in as RC
    wholenumber_t newVal = primary / 1000;
    RexxInteger *rc = new_integer(newVal);
    exobj->put(rc, GlobalNames::RC);

    // get the text for the primary error message
    RexxString *errortext = Interpreter::getMessageText(primary);
    // we can have an error for the error!
    if (errortext == OREF_NULL)
    {
        reportException(Error_Execution_error_condition, code);
    }
    exobj->put(errortext, GlobalNames::ERRORTEXT);

    // handle the message substitution values (raw form)
    // only the secondary message has substitutions, but we
    // fill in substitutions parameters into the condition object
    // anyway.
    if (additional == OREF_NULL)
    {
        additional = new_array((size_t)0);
    }

    // add this in
    exobj->put(additional, GlobalNames::ADDITIONAL);

    // do we have a secondary message?
    if (primary != errcode)
    {
        // build the message and add to the condition object
        RexxString *message = buildMessage(errcode, additional);
        exobj->put(message, GlobalNames::MESSAGE);
    }
    else
    {
        // make this explicitly .nil
        exobj->put(TheNilObject, GlobalNames::MESSAGE);
    }

    // the description string (rare for exceptions)
    if (description == OREF_NULL)
    {
        // use an explicit null string
        exobj->put(GlobalNames::NULLSTRING, GlobalNames::DESCRIPTION);
    }
    else
    {
        exobj->put(description, GlobalNames::DESCRIPTION);
    }

    if (result != OREF_NULL)
    {
        exobj->put(result, GlobalNames::RESULT);
    }

    // add in all location-specific information
    generateProgramInformation(exobj);

    // the condition name is always SYNTAX
    exobj->put(GlobalNames::SYNTAX, GlobalNames::CONDITION);
    // fill in the propagation status.  This is always false for the first
    // potential trap level, gets turned to true if this goes down levels.
    exobj->put(TheFalseObject, GlobalNames::PROPAGATED);
    // raised by the interpreter or RAISE, not thrown (RFE #31)
    exobj->put(TheFalseObject, GlobalNames::THROWN);

    return exobj;
}


/**
 * Add program location-specific information to a condition object.
 *
 * @param exobj  The exception object being constructed.
 */
void Activity::generateProgramInformation(DirectoryClass *exobj)
{
    // create lists for both the stack frames and the traceback lines
    ListClass *stackFrames = new_list();
    exobj->put(stackFrames, GlobalNames::STACKFRAMES);
    ListClass *traceback = new_list();
    exobj->put(traceback, GlobalNames::TRACEBACK);

    ActivationFrame *frame = activationFrames;

    PackageClass *package = OREF_NULL;
    StackFrameClass *firstFrame = OREF_NULL;

    while (frame != NULL)
    {
        Protected<StackFrameClass> stackFrame = frame->createStackFrame();
        // save the topmost package object we can find for error reporting
        if (package == OREF_NULL && frame->getPackage() != OREF_NULL)
        {
            firstFrame = stackFrame;
            package = frame->getPackage();
        }
        stackFrames->append(stackFrame);
        traceback->append(stackFrame->getTraceLine());
        frame = frame->next;
    }

    if (firstFrame != OREF_NULL)
    {
        RexxObject *lineNumber = firstFrame->getLine();
        if (lineNumber != TheNilObject)
        {
            // add the line number information
            exobj->put(lineNumber, GlobalNames::POSITION);
        }
    }

    // if we have source, and this is not part of the interpreter image,
    // add program information
    if (package != OREF_NULL)
    {
        exobj->put(package->getProgramName(), GlobalNames::PROGRAM);
        exobj->put(package, GlobalNames::PACKAGE_REF);
    }
    else
    {
        // if not available, then this is explicitly a NULLSTRING.
        exobj->put(GlobalNames::NULLSTRING, GlobalNames::PROGRAM);
    }
}


/**
 * The location information of the current point of execution (stack
 * frames, traceback, position, program, package), as
 * generateProgramInformation() puts it in a condition object: kept for
 * an error that is raised later, once the frames have ended (bug #2214).
 *
 * @return A directory with the location information.
 */
DirectoryClass *Activity::currentLocation()
{
    Protected<DirectoryClass> location = new_directory();
    generateProgramInformation(location);
    return location;
}


/**
 * Generate a list of stack frames for an Exception object.
 *
 * @param skipFirst Determines if we should skip the first frame.  Used primarily
 *                  for the RexxContext stackFrames() method to avoid returning
 *                  the stackframes method as the first item.
 *
 * @return An array of the stack frames in the call context.
 */
ArrayClass* Activity::generateStackFrames(bool skipFirst)
{
    // create lists for both the stack frames and the traceback lines
    ArrayClass *stackFrames = new_array((size_t)0);
    ProtectedObject p(stackFrames);

    ActivationFrame *frame = activationFrames;

    while (frame != NULL)
    {
        // if asked to skip the first frame, just turn the flag off
        // and go around again
        if (skipFirst)
        {
            skipFirst = false;
        }
        else
        {
            Protected<StackFrameClass> stackFrame = frame->createStackFrame();
            stackFrames->append(stackFrame);
        }
        frame = frame->next;
    }
    return stackFrames;
}


/**
 * Generate the caller's stack frame.
 *
 * @param skipFirst Determines if we should skip the first frame:
 *                  false for reply in RexxActivation::run(...),
 *                  true for Message::start() and in the general case.
 *
 * @return The stackframe of the caller which caused a spawned activity.
 */
StackFrameClass* Activity::generateCallerStackFrame(bool skipFirst)
{
    ActivationFrame *frame = activationFrames;
    StackFrameClass *callerStackFrame = NULL;

    if (frame && skipFirst)
    {
        frame = frame->next;
    }
    if (frame)
    {
        callerStackFrame = frame->createStackFrame();
    }
    return callerStackFrame;
}


/**
 * Generates and saves a StringTable to store stackFrame infos of oldActivity in newActivity
 * (for TraceObject), used by MessageClass::start().
 *
 */
void Activity::setCallerStackFrameAsStringTable(Activity *oldActivity, Activity *newActivity, bool skipFirst)
{
    // get caller stackframe, if any
    Protected<StackFrameClass> oldActivityStackFrame = oldActivity -> generateCallerStackFrame(skipFirst);
    // returns a StringTable that may be empty if oldActivityStackFrame==NULLOBJECT
    newActivity -> spawnerStackFrameInfo=RexxActivation::getStackFrameAsStringTable(oldActivityStackFrame);
    // save thread ID to indicate from which thread ID the spawnReply() came from (helpful, e.g., if StringTable is empty)
    newActivity -> spawnerStackFrameInfo -> put(new_integer(oldActivity -> getIdntfr()), GlobalNames::THREAD);
    return;
}



/**
 * Build a message and perform the indicated substitutions.
 *
 * @param messageCode
 *               The target message code
 * @param substitutions
 *               An array of substitution values
 *
 * @return The message with the substitution values inserted.
 */
RexxString* Activity::buildMessage(wholenumber_t messageCode, ArrayClass *substitutions)
{
    // retrieve the secondary message
    RexxString *message = Interpreter::getMessageText(messageCode);
    // bad message if we can't find this
    if (message == OREF_NULL)
    {
        // show the code in the "nn.nnn" form of a CODE (93.9),
        // not as the internal number (93009)
        char work[32];
        snprintf(work, sizeof(work), "%d.%d", (int)(messageCode / 1000), (int)(messageCode % 1000));
        reportException(Error_Execution_error_condition, new_string(work));
    }
    // do required substitutions
    return messageSubstitution(message, substitutions);
}


/**
 * Perform any required message substitutions on the secondary
 * error message.
 *
 * @param message    The error text.  Substitution parameters are marked
 *                   inside the messages.
 * @param additional The array of values to substitute.
 *
 * @return The formatted string.
 */
RexxString* Activity::messageSubstitution(RexxString *message, ArrayClass  *additional)
{
    // getting the string value of a substitution can run Rexx code (OBJECTNAME),
    // and the message text is usually a new string that nothing else holds
    ProtectedObject p1(message);
    ProtectedObject p2(additional);

    size_t substitutions = additional->size();
    // build this up into a mutable buffer.
    Protected<MutableBuffer> newMessage = new MutableBuffer();

    const char *messageData = message->getStringData();
    size_t searchOffset = 0;

    for (size_t i = 1; i <= substitutions; i++)
    {
        // search for the substibution value
        size_t subposition = message->pos(GlobalNames::AND, searchOffset);
        // no more '&' markers found in the message, we're done building.
        if (subposition == 0)
        {
            break;
        }

        // append the next message section to the buffer
        newMessage->append(messageData + searchOffset, subposition - searchOffset - 1);
        // this will be where we start searching for the next one.
        searchOffset = subposition + 1;

        // get the character following the '&'.  This should be a numeric
        // substitution number.  We only support digits 1-9.
        // NOTE:  pos returns the position origin 1, but getChar()
        // is origin 0.  This really picks up the next character.
        size_t selector = message->getChar(subposition);
        // the append below can need a larger buffer, so this must be protected too
        Protected<RexxString> stringVal = GlobalNames::NULLSTRING;
        // if this a bad selector, substitute anyway, but give a generic marker
        if (selector < '0' || selector > '9')
        {
            stringVal = new_string("<BAD MESSAGE>");
        }
        else
        {
            // now get the value from the substitutions array
            selector -= '0';
            // still in range?  Convert to a string value and add to the message
            if (selector <= substitutions)
            {
                RexxInternalObject *value = additional->get(selector);
                if (value != OREF_NULL)
                {
                    // do this carefully, we need to try to avoid recursion errors.
                    // We may be here already: the code that runs can need a
                    // message too (for a traceback line, for instance), so
                    // these are set back to what they were
                    bool oldRequestingString = requestingString;
                    bool oldStackcheck = stackcheck;
                    requestingString = true;
                    stackcheck = false;
                    // save the actitivation level in case there's an error unwind for an unhandled
                    // exception;
                    size_t activityLevel = getActivationLevel();
                    // and the frame that is running now
                    ActivationBase *currentFrame = topStackFrame;
                    // do this under a try block to intercept problems
                    try
                    {
                        stringVal = value->stringValue();
                    }
                    catch (ActivityException)
                    {
                        // we use the default object name if there are any problems
                        stringVal = value->defaultName();
                    }

                    // make sure we get restored to the same base activation level.
                    restoreActivationLevel(activityLevel);
                    // returning to normal operations.
                    requestingString = oldRequestingString;
                    stackcheck = oldStackcheck;
                    // if there was a problem, the frames of the code that ran
                    // are still on the stack.  Remove them, or the error we
                    // are building the message for would be raised in them,
                    // and not in the frame it belongs to.
                    while (topStackFrame != currentFrame)
                    {
                        popStackFrame(topStackFrame);
                    }
                }
            }
        }
        // add on the message substitutions
        newMessage->append(stringVal);
    }
    // append the remainder of the message to the buffer and convert to a string.
    newMessage->append(messageData + searchOffset, message->getLength() - searchOffset);
    return newMessage->makeString();
}


/**
 * Reraise an exception object in a prior context.
 *
 * @param exobj  The exception object with the syntax information.
 */
void Activity::reraiseException(DirectoryClass *exobj)
{
    // keep the condition object anchored while it propagates: the native
    // activation that held it is popped by raisePropagate() before a Rexx
    // frame traps it, and a collection in between would take it
    conditionobj = exobj;
    RexxActivation *activation = getCurrentRexxFrame();
    // have a target activation?  Replace the
    // package information from the original with the current.
    if (activation != OREF_NULL)
    {
        PackageClass *package = activation->getPackageObject();
        // set the position and program name
        exobj->put(new_integer(activation->currentLine()), GlobalNames::POSITION);
        exobj->put(package->getProgramName(), GlobalNames::PROGRAM);
        exobj->put(package, GlobalNames::PACKAGE_REF);
    }
    else
    {
        // remove the old package information.
        exobj->remove(GlobalNames::POSITION);
        exobj->remove(GlobalNames::PROGRAM);
        exobj->remove(GlobalNames::PACKAGE_REF);
    }

    // redo the message information from the error code (the object
    // ~result raises again can have been changed by Rexx code).  A thrown
    // condition other than SYNTAX has none (RFE #31)
    RexxString *condition = (RexxString *)exobj->get(GlobalNames::CONDITION);
    if (condition != OREF_NULL && isString(condition) && condition->strCompare(GlobalNames::SYNTAX))
    {
        completeSyntaxCondition(exobj);
    }

    raisePropagate(exobj);
}


/**
 * Propagate a condition down the chain of activations
 *
 * @param conditionObj
 *               The condition object.
 */
void Activity::raisePropagate(DirectoryClass *conditionObj)
{
    // conditionobj may no longer hold this once a frame has been removed
    ProtectedObject p(conditionObj);
    RexxString *condition = (RexxString *)conditionObj->get(GlobalNames::CONDITION);
    ActivationBase *activation = getTopStackFrame();

    // loop to the top of the stack
    while (activation != OREF_NULL)
    {
        // give this one a chance to trap (will never return for trapped
        // PROPAGATE conditions).  These will be syntax errors and can only be
        // trapped via SIGNAL.
        activation->trap(condition, conditionObj);
        // make sure this is marked as propagated after the first...probably
        // already done, but it doesn't hurt to ensure this.
        conditionObj->put(TheTrueObject, GlobalNames::PROPAGATED);
        // if we've unwound to the stack base and not been trapped, we need
        // to fall through to the kill processing.  The stackbase should have trapped
        // this.  We never cleanup the stackbase activation though.
        if (activation->isStackBase())
        {
            break;
        }
        // clean up this stack frame
        popStackFrame(activation);
        activation = getTopStackFrame();
    }
    // not trapped, so kill the activity for this error
    kill(conditionObj);
}


/**
 * Throw a condition with THROW (RFE #31): it is raised where THROW
 * runs, and if that level does not catch it, it goes from caller to
 * caller until something catches it, as a SYNTAX error does.  This
 * does not return.
 *
 * @param conditionObj
 *               The condition object.
 */
void Activity::throwCondition(DirectoryClass *conditionObj)
{
    // anchored while it propagates (see reraiseException()); protected too,
    // because an error while a frame is terminated replaces conditionobj
    ProtectedObject p(conditionObj);
    conditionobj = conditionObj;
    conditionObj->put(TheTrueObject, GlobalNames::THROWN);
    conditionObj->put(TheFalseObject, GlobalNames::PROPAGATED);

    // as for an error (see raiseException())
    ActivationBase *topFrame = getTopStackFrame();
    RexxActivation *activation = getCurrentRexxFrame();
    if (topFrame == activation)
    {
        while (activation != OREF_NULL && activation->isForwarded())
        {
            popStackFrame(activation);
            activation = getCurrentRexxFrame();
        }
    }
    else
    {
        activation = NULL;
    }

    if (!raiseCondition(conditionObj))
    {
        conditionObj->put(TheTrueObject, GlobalNames::PROPAGATED);
        if (activation != OREF_NULL)
        {
            unwindToFrame(activation);
            popStackFrame(activation);
        }
        raisePropagate(conditionObj);
    }
    // (a CALL ON trap does not catch a thrown condition, see trap(): a
    // Rexx activation that catches it does not return here)
}


/**
 * A HALT that came while ooRexx's own code ran (a method of DateTime, File,
 * Set...: Rexx code in the image) is meant for the program that called it.
 * That code has no trap for it, and the program cannot give it one: without
 * this, the program would get error 4.1 instead of the HALT.
 *
 * @param description
 *               The description of the HALT.
 *
 * @return false, if the program does not trap HALT where it called (the caller
 *         reports 4.1, as for any code). true, if it is CALL ON HALT: our code
 *         goes on, and the HALT is taken when it has returned. For SIGNAL ON
 *         HALT or a CATCH clause this does not return: our code ends.
 */
bool Activity::haltCaller(RexxString *description)
{
    ActivationBase *caller = getTopStackFrame();
    while (caller != OREF_NULL && !caller->isStackBase() &&
           (!isOfClass(Activation, caller) || ((RexxActivation *)caller)->isOwnCode()))
    {
        caller = caller->getPreviousStackFrame();
    }
    if (caller == OREF_NULL || caller->isStackBase() || !caller->willTrap(GlobalNames::HALT))
    {
        return false;
    }
    RexxActivation *program = (RexxActivation *)caller;
    if (program->haltIsCallOn())
    {
        haltRequestDescription = description;
        haltRequestDepth = program->getStackFrameDepth();
        haltRequest.store(true, std::memory_order_release);
        return true;
    }
    Protected<DirectoryClass> condition = createConditionObject(GlobalNames::HALT, OREF_NULL, description, OREF_NULL, OREF_NULL);
    conditionobj = condition;
    condition->put(TheTrueObject, GlobalNames::PROPAGATED);
    unwindToFrame(program);
    program->trap(GlobalNames::HALT, condition);
    return false;
}


/**
 * Create the condition object of a THROW, or of the Throw() API, and
 * throw it (RFE #31).  This does not return.
 *
 * @param condition The condition name, in uppercase ("USER name" for a
 *                  user condition).
 * @param rc        The RC (ERROR and FAILURE), or, for SYNTAX, the error
 *                  number as an Integer (major * 1000 + minor).
 * @param description
 *                  The DESCRIPTION, or OREF_NULL.
 * @param additional
 *                  The ADDITIONAL information, or OREF_NULL.  For SYNTAX,
 *                  the Array of substitution values.
 */
void Activity::throwNewCondition(RexxString *condition, RexxObject *rc, RexxString *description, RexxObject *additional)
{
    Protected<DirectoryClass> conditionObj;
    // THROW SYNTAX: an error, as RAISE SYNTAX raises it
    if (condition->strCompare(GlobalNames::SYNTAX))
    {
        conditionObj = createExceptionObject((RexxErrorCodes)((RexxInteger *)rc)->getValue(), description, (ArrayClass *)additional, OREF_NULL);
    }
    else
    {
        conditionObj = createConditionObject(condition, rc, description, additional, OREF_NULL);
    }
    throwCondition(conditionObj);
}


/**
 * The Throw() API (RFE #31): throw a condition from native code, as
 * the THROW instruction does.  The arguments are checked as THROW
 * checks them; then the condition is thrown, and this does not return:
 * the native method, routine or exit ends here.
 *
 * @param name      The condition name, as for RaiseCondition(): one of
 *                  the names THROW accepts, with "USER name" for a user
 *                  condition.
 * @param rc        The RC: required for ERROR, FAILURE and SYNTAX (for
 *                  SYNTAX, the error code as in Rexx, "nn.nnn", or "nn",
 *                  CODE nn.0, as for THROW SYNTAX nn), and not allowed
 *                  for any other condition.
 * @param description
 *                  The description, or OREF_NULL.
 * @param additional
 *                  The additional information, or OREF_NULL.  For SYNTAX,
 *                  an Array of substitution values.
 */
void Activity::apiThrow(const char *name, RexxObject *rc, RexxObject *description, RexxObject *additional)
{
    if (name == NULL)
    {
        reportException(Error_Incorrect_method_condition_name, GlobalNames::NULLSTRING);
    }
    Protected<RexxString> condition = new_upper_string(name);
    // the names THROW accepts: one word, or USER and the user condition's name
    wholenumber_t words = condition->words()->getValue();
    Protected<RexxString> first = words == 0 ? GlobalNames::NULLSTRING : condition->word(IntegerOne);
    if (first->strCompare("USER"))
    {
        if (words != 2)
        {
            reportException(Error_Incorrect_method_condition_name, new_string(name));
        }
        // "USER name", with one blank, as THROW USER name has it
        condition = first->concatWith(condition->word(IntegerTwo), ' ');
    }
    else if (words != 1 ||
        !(first->strCompare(GlobalNames::ERRORNAME) || first->strCompare(GlobalNames::FAILURE) ||
          first->strCompare(GlobalNames::SYNTAX) || first->strCompare(GlobalNames::HALT) ||
          first->strCompare(GlobalNames::LOSTDIGITS) || first->strCompare(GlobalNames::NOMETHOD) ||
          first->strCompare(GlobalNames::NOSTRING) || first->strCompare(GlobalNames::NOTREADY) ||
          first->strCompare(GlobalNames::NOVALUE)))
    {
        reportException(Error_Incorrect_method_condition_name, new_string(name));
    }
    else
    {
        // the name without the blanks around it, as THROW has it
        condition = (RexxString *)first;
    }

    // an RC with ERROR, FAILURE and SYNTAX, and with nothing else
    bool hasRC = condition->strCompare(GlobalNames::ERRORNAME) || condition->strCompare(GlobalNames::FAILURE) ||
        condition->strCompare(GlobalNames::SYNTAX);
    if (hasRC && rc == OREF_NULL)
    {
        reportException(Error_Incorrect_method_throw_rc_missing, condition);
    }
    if (!hasRC && rc != OREF_NULL)
    {
        reportException(Error_Incorrect_method_throw_rc_extra, condition);
    }
    if (description != OREF_NULL && !isString(description))
    {
        reportException(Error_Incorrect_method_throw_description, description);
    }

    Protected<RexxObject> rcValue = rc;
    Protected<RexxObject> additionalValue = additional;
    Protected<RexxString> descriptionValue = (RexxString *)description;
    // as THROW SYNTAX does (see RexxInstructionRaise::execute())
    if (condition->strCompare(GlobalNames::SYNTAX))
    {
        rcValue = new_integer(Interpreter::syntaxErrorNumber(rc, true));
        if (descriptionValue.isNull())
        {
            descriptionValue = GlobalNames::NULLSTRING;
        }
        if (additionalValue.isNull())
        {
            additionalValue = new_array();
        }
        else
        {
            // compared through a plain pointer (MSVC: C2666 with Protected)
            RexxObject *array = additional->requestArray();
            if (array == TheNilObject || ((ArrayClass *)array)->isMultiDimensional())
            {
                reportException(Error_Execution_syntax_additional);
            }
            additionalValue = array;
        }
    }
    throwNewCondition(condition, rcValue, descriptionValue, additionalValue);
}

/**
 * Sets a flag for as long as it exists, and gives it back the
 * value it had, however the block is left.
 */
class FlagSetter
{
 public:
    FlagSetter(bool &f, bool value = true) : flag(f), saved(f) { flag = value; }
    ~FlagSetter() { flag = saved; }

 private:
    bool &flag;
    bool saved;
};


/**
 * Display information from an exception object.
 *
 * @param exobj  The exception object.
 */
void Activity::display(DirectoryClass *exobj)
{
    // a .traceoutput target that fails now must not raise its error again,
    // and once it has failed the rest goes to the console (see traceOutput())
    FlagSetter displaying(displayingCondition);
    FlagSetter failed(traceTargetFailed, false);

    // get the traceback info.  Rexx code can change the list, or put
    // something else in its place, so check what we display
    RexxInternalObject *trace_backList = exobj->get(GlobalNames::TRACEBACK);
    if (trace_backList != OREF_NULL && isOfClass(List, trace_backList))
    {
        ArrayClass *trace_back = ((ListClass *)trace_backList)->makeArray();
        ProtectedObject p(trace_back);

        // display each of the traceback lines
        size_t tracebackSize = trace_back->size();

        for (size_t i = 1; i <= tracebackSize; i++)
        {
            RexxInternalObject *line = trace_back->get(i);
            // if we have a real line, write it out
            if (line != OREF_NULL && line != TheNilObject)
            {
                // not a string: its default name, which runs no Rexx code
                Protected<RexxString> text = isOfClassType(String, line) ? (RexxString *)line : line->defaultName();
                RexxActivation::displayUsingTraceOutput(this, currentRexxFrame, text);
            }
        }
    }

#if defined(ORX_WASM)
    // what follows is an error message (the host may tell it from trace)
    OutputMark errorMark(0, 2);
#endif

    // get the error code, and format a message header
    RexxString *rc = (RexxString *)exobj->get(GlobalNames::RC);
    wholenumber_t errorCode = Interpreter::messageNumber(rc);
    Protected<RexxString> text = Interpreter::getMessageText(Message_Translations_error);

    // get the program name
    RexxString *programname = (RexxString *)exobj->get(GlobalNames::PROGRAM);
    // add on the error number
    text = text->concatWith(rc->requestString(), ' ');

    // add on the program name if we have one.
    if (programname != OREF_NULL && programname != GlobalNames::NULLSTRING)
    {
        text = text->concatWith(Interpreter::getMessageText(Message_Translations_running), ' ');
        text = text->concatWith(programname, ' ');

        // if we have a line position, add that on also
        RexxInternalObject *position = exobj->get(GlobalNames::POSITION);
        if (position != OREF_NULL)
        {
            text = text->concatWith(Interpreter::getMessageText(Message_Translations_line), ' ');
            text = text->concatWith(position->requestString(), ' ');
        }
    }
    text = text->concatWithCstring(":  ");

    // and finally the primary error message
    text = text->concat((RexxString *)exobj->get(GlobalNames::ERRORTEXT));
    RexxActivation::displayUsingTraceOutput(this, currentRexxFrame, text);

    // now add the secondary message if we have one.
    RexxString *secondary = (RexxString *)exobj->get(GlobalNames::MESSAGE);
    if (secondary != OREF_NULL && secondary != (RexxString *)TheNilObject)
    {
        rc = (RexxString *)exobj->get(GlobalNames::CODE);
        errorCode = Interpreter::messageNumber(rc);
        text = Interpreter::getMessageText(Message_Translations_error);

        text = text->concatWith((RexxString *)rc, ' ');
        text = text->concatWithCstring(":  ");
        text = text->concat(secondary);

        // and write that out also
        RexxActivation::displayUsingTraceOutput(this, currentRexxFrame, text);
    }
}


/**
 * Display information about an error in interactive debug.
 *
 * @param exobj  The exception object.
 *
 * @return
 */
void Activity::displayDebug(DirectoryClass *exobj)
{
#if defined(ORX_WASM)
    OutputMark errorMark(0, 2);
#endif

    // see display()
    FlagSetter displaying(displayingCondition);
    FlagSetter failed(traceTargetFailed, false);

    // get the leading part to indicate this is a debug error, then compose the full
    // message
    RexxString *text = Interpreter::getMessageText(Message_Translations_debug_error);
    text = text->concatWith((exobj->get(GlobalNames::RC))->requestString(), ' ');
    text = text->concatWithCstring(":  ");
    text = text->concatWith((RexxString *)exobj->get(GlobalNames::ERRORTEXT), ' ');
    RexxActivation::displayUsingTraceOutput(this, currentRexxFrame, text);


    // now any secondary message
    RexxString *secondary = (RexxString *)exobj->get(GlobalNames::MESSAGE);
    if (secondary != OREF_NULL && secondary != (RexxString *)TheNilObject)
    {
        text = Interpreter::getMessageText(Message_Translations_debug_error);
        text = text->concatWith((RexxString *)exobj->get(GlobalNames::CODE), ' ');
        text = text->concatWithCstring(":  ");
        text = text->concat(secondary);
        RexxActivation::displayUsingTraceOutput(this, currentRexxFrame, text);
    }
}


/**
 * Release an activity to run
 */
void Activity::run()
{
    // post all of the semaphores.  The activity will be waiting
    // on one of these on another thread, so we yield control to
    // give the other thread a chance to run.
    guardSem.post();
    reserveSem.post();
    runSem.post();
    yield();
}



/**
 * Run a message object on a spawned thread.
 *
 * @param target The target message object.
 */
void Activity::run(MessageClass *target)
{
    // set the dispatch message, then go release the thread to
    // start running.
    dispatchMessage = target;
    run();
}


/**
 * Check the activation stack to see if we need to expand the size.
 */
void Activity::checkActivationStack()
{
    // no room for a new stack frame?  need to expand the stack
    if (stackFrameDepth == activationStackSize)
    {
        // allocate a larger stack
        InternalStack *newstack = new_internalstack(activationStackSize * 2);
        // now copy all of the entries over to the new frame stack
        for (size_t i = activationStackSize; i != 0; i--)
        {
            newstack->push(activations->peek(i - 1));
        }
        // update the frame information
        activations = newstack;
        activationStackSize *= 2;
    }
}


/**
 * Update the top of the stack markers after a push or a pop
 * operation on the stack frame.
 */
void Activity::updateFrameMarkers()
{
    // we have a new top entry...get this from the stack and adjust
    // the markers appropriately
    topStackFrame = (ActivationBase *)activations->getTop();
    // the new activation is the new top and there may or may not be
    // a rexx context to deal with
    currentRexxFrame = topStackFrame->findRexxContext();
    ;

    // update the numeric settings
    numericSettings = topStackFrame->getNumericSettings();
    // this should be true, but make sure we don't clobber the global settings accidentally
    if (ActivityManager::currentActivity == this)
    {
        Numerics::setCurrentSettings(numericSettings);
    }
}


/**
 * Push a Rexx code activation on to the stack frame.
 *
 * @param new_activation
 *               The new activation to add.
 */
void Activity::pushStackFrame(ActivationBase *new_activation)
{
    checkActivationStack();         // make sure the stack is not filled
    // push on to the stack and bump the depth
    activations->push(new_activation);
    stackFrameDepth++;
    new_activation->setStackFrameDepth(stackFrameDepth);
    // update the frame information.
    // if we're not creating a new frame set, link up the new frame with its predecessor
    if (!new_activation->isStackBase())
    {
        new_activation->setPreviousStackFrame(topStackFrame);
    }
    updateFrameMarkers();
}


/**
 * Create a new set of activation stack frames on this activity.
 * The new frame will have a NativeActivation that's marked
 * as a stack base frame.  Additional call frames are pushed on
 * top of that activation.  Any operations that unwind the
 * stack frames will stop when they hit the activation stack
 * base.
 */
void Activity::createNewActivationStack()
{
    // make sure we have a new stack
    checkActivationStack();
    // This is a root activation that will allow API functions to be called
    // on this thread without having an active bit of ooRexx code first.
    NativeActivation *new_activation = ActivityManager::newNativeActivation(this);
    // this indicates this is a new stack basepoint. Error/rollbacks will terminate
    // at this point.
    new_activation->setStackBase();
    // create a new root element on the stack and bump the depth indicator
    activations->push(new_activation);
    stackFrameDepth++;
    new_activation->setStackFrameDepth(stackFrameDepth);
    // update the frame information.
    updateFrameMarkers();
}


/**
 * Pop the top activation from the frame stack.
 *
 * @param reply  Indicates we're popping the frame for a reply operation.  In that
 *               case, we can't return the frame to the activation cache.
 */
void Activity::popStackFrame(bool  reply)
{
    // pop off the top elements and reduce the depth
    ActivationBase *poppedStackFrame = (ActivationBase *)activations->pop();
    stackFrameDepth--;

    // did we just pop off the last element of a stack frame?  This should not happen, so
    // push it back on to the stack
    if (poppedStackFrame->isStackBase())
    {
        activations->push(poppedStackFrame);
        stackFrameDepth++;
    }
    else
    {
        // update the frame information.
        updateFrameMarkers();

        // if this is not a reply operation and the frame we just removed is
        // a Rexx activation, we can just cache this.
        if (!reply)
        {
            // the popped stack frame might still be in the save stack, but can
            // also contain pointers back to locations on the C stack.  Make sure
            // that this never tries to mark anything in case of a garbage collection
            poppedStackFrame->setHasNoReferences();
        }
    }
}


/**
 * Take what a Rexx activation called, directly or not, out of the
 * list of activation frames.  This is for an activation that is
 * being terminated by an error: the C++ code of the calls has not
 * returned yet, but their activations are no longer there.
 *
 * @param activation The Rexx activation.
 */
void Activity::disableCalledFrames(ActivationBase *activation)
{
    ActivationFrame *frame = activationFrames;
    while (frame != NULL && !frame->isFrameOf(activation))
    {
        frame = frame->next;
    }
    // not there if its run() has returned
    if (frame != NULL)
    {
        while (activationFrames != frame)
        {
            activationFrames->disableFrame();
        }
    }
}


/**
 * Clean up a popped stack frame.
 *
 * @param poppedStackFrame
 */
void Activity::cleanupStackFrame(ActivationBase *poppedStackFrame)
{
    // the frame is no longer in the activation stack, and its termination can
    // run Rexx code (closing its streams)
    ProtectedObject p(poppedStackFrame);
    // what this frame called has been terminated already, and nothing protects
    // it, but it is still in the list that tracebacks are built from
    if (poppedStackFrame->isRexxContext())
    {
        disableCalledFrames(poppedStackFrame);
    }
    // make sure this frame is terminated first
    poppedStackFrame->termination();
    // ensure this never marks anything
    poppedStackFrame->setHasNoReferences();
}


/**
 * Pop entries off the stack frame upto and including the
 * target activation.
 *
 * @param target The target for the pop operation.
 */
void Activity::popStackFrame(ActivationBase *target)
{
    ActivationBase *poppedStackFrame = (ActivationBase *)activations->pop();
    stackFrameDepth--;
    // pop off the top elements and reduce the depth
    while (poppedStackFrame != target)
    {
        // clean this up and potentially cache
        cleanupStackFrame(poppedStackFrame);
        poppedStackFrame = (ActivationBase *)activations->pop();
        stackFrameDepth--;
    }

    // clean this up and potentially cache
    cleanupStackFrame(poppedStackFrame);
    // update the frame information.
    updateFrameMarkers();
}


/**
 * Unwind the stack frames back to the base
 * frame.
 */
void Activity::unwindStackFrame()
{
    // pop activations off until we find the one at the base of the stack.
    while (stackFrameDepth > 0)
    {
        // check the top activation.  If it's a stack base item, then
        // we've reached the unwind point.
        ActivationBase *poppedActivation = (ActivationBase *)activations->pop();
        stackFrameDepth--;
        if (poppedActivation->isStackBase())
        {
            // at the very base of the activity, we keep a base item.  If this
            // is the bottom stack frame here, then push it back on.
            if (stackFrameDepth == 0)
            {
                activations->push(poppedActivation);
                stackFrameDepth++;
            }
            break;
        }
    }

    // update the frame information.
    updateFrameMarkers();
}


/**
 * Unwind the stack frame down to a given depth.
 *
 * @param depth  The target frame depth.
 */
void Activity::unwindToDepth(size_t depth)
{
    // pop elements until we unwind to the target
    while (stackFrameDepth > depth)
    {
        activations->pop();
        stackFrameDepth--;
    }

    // update the frame information.
    updateFrameMarkers();
}


/**
 * Unwind to a particular stack frame, terminating each frame
 * in turn;
 *
 * @param frame  The target frame
 */
void Activity::unwindToFrame(RexxActivation *frame)
{
    ActivationBase *activation;

    // keep popping frames until we find the tarte frame
    while ((activation = getTopStackFrame()) != frame)
    {
        popStackFrame(activation);
    }
}


/**
 * Set up an activity as a root activity used either for a main
 * interpreter thread or an attached thread.
 *
 * @param interpreter
 *               The interpreter instance this thread belongs to.
 */
void Activity::setupAttachedActivity(InterpreterInstance *interpreter)
{
    // associate this with the instance
    addToInstance(interpreter);

    // mark this as an attached activity
    attachCount++;
    // also mark this as being on a thread not originally controlled by the
    // interpreter. This indicates that the base of the activity is the attach point
    newThreadAttached = true;
    // This is a root activation that will allow API functions to be called
    // on this thread without having an active bit of ooRexx code first.
    createNewActivationStack();
}


/**
 * Set up an activity as a root activity used either for a main
 * interpreter thread or an attached thread.
 *
 * @param interpreter
 *               The interpreter instance this thread belongs to.
 */
void Activity::addToInstance(InterpreterInstance *interpreter)
{
    // we're associated with this instance
    instance = interpreter;
    // create a thread context that we can hand out when needed.
    threadContext.threadContext.instance = instance->getInstanceContext();
    threadContext.threadContext.functions = &threadContextFunctions;
    threadContext.owningActivity = this;

    // go copy the exit definitions
    setupExits();
}


/**
 * Process for copying the exit definitions from the
 * hosting instance.
 */
void Activity::setupExits()
{
    // set the appropriate exit interlocks
    queryTrcHlt();
}


/**
 * Complete initialization of the thread context function
 * vector by filling in the constant objects.
 */
void Activity::initializeThreadContext()
{
    threadContextFunctions.RexxNil = (RexxObjectPtr)TheNilObject;
    threadContextFunctions.RexxTrue = (RexxObjectPtr)TheTrueObject;
    threadContextFunctions.RexxFalse = (RexxObjectPtr)TheFalseObject;
    threadContextFunctions.RexxNullString = (RexxStringObject)GlobalNames::NULLSTRING;
}


/**
 * Detach a thread from the interpreter instance,
 */
void Activity::detachThread()
{
    instance->detachThread(this);
}


/**
 * Cleanup the resources for a detached activity, including
 * removing the suspended state from a pushed activity nest.
 */
void Activity::detachInstance()
{
    // Undo this attached status
    instance = OREF_NULL;

    // clear the attach trackers
    attachCount = 0;
    newThreadAttached = false;
    // if there's a nesting situation, restore the activity to active state.
    if (nestedActivity != OREF_NULL)
    {
        nestedActivity->setSuspended(false);
    }
    nestedActivity = OREF_NULL;

    // also clean up references to other objects anchored in this activity
    oldActivity = OREF_NULL;
    conditionobj = OREF_NULL;
    dispatchMessage = OREF_NULL;
    waitingObject = OREF_NULL;
}


/**
 * Handle a nested attach on an Activity. In this situation,
 * a program has exited the Rexx code to native code, which
 * then has used AttachThread() to access API services. We
 * Reuse the activity, but push another NativeActivation
 * instance on to the stack to anchor allocated objects.
 */
void Activity::nestAttach()
{
    attachCount++;
    // Creating the activation stack needs to allocate objects, so we need go grab
    // the kernel lock before doing this
    requestAccess();
    // create the base marker for anchoring any objects returned by
    // this instance.
    createNewActivationStack();
    // we're in a state here where we need the access for a short window to
    // allocate the objects for the stack, but we will be requesting it again
    // once the nesting is complete, so we need to release it again now.
    releaseAccess();
}


/**
 * Return from a nested attach. We need to pop our dummy
 * native activation from the stack so that objects in the
 * local reference table can be GC'd.
 */
void Activity::returnAttach()
{
    attachCount--;
    // remove the stack frame we created as a GC anchor so that objects
    // obtained using this nested thread instance can be GC'd.

    // This is just a precaution. It might be possible that there are other activations
    // present, so make sure we get back to a base activation.
    while (!topStackFrame->isStackBase())
    {
        // if we're not to the very base of the stack, terminate the frame
        popStackFrame(topStackFrame);
    }

    // NB: popStackframe has protections against popping a stack base activation,
    // so we need to handle this activity here otherwise this ends up being a NOP.
    ActivationBase *poppedStackFrame = (ActivationBase *)activations->pop();
    stackFrameDepth--;
    // the popped stack frame might still be in the save stack, but can
    // also contain pointers back to locations on the C stack.  Make sure
    // that this never tries to mark anything in case of a garbage collection
    poppedStackFrame->setHasNoReferences();

    // and make sure all of the frame markers are reset.
    updateFrameMarkers();
}


/**
 * Release the kernel access because code is going to "leave"
 * the kernel.  This prepares for this by adding a native
 * activation on to the stack to act as a server for the
 * external call.  This way new native methods do not need to
 * be created just to get an activation created
 */
void Activity::exitKernel()
{
    // create new activation frame using the current Rexx frame (which can be null, but
    // is not likely to be).
    NativeActivation *new_activation = ActivityManager::newNativeActivation(this, currentRexxFrame);
    // this becomes the new top activation.  We also turn on the variable pool for
    // this situation.
    pushStackFrame(new_activation);
    new_activation->enableVariablepool();
    // release the kernel in preparation for exiting
    releaseAccess();
}


/**
 * Recover the kernel access and pop the native activation
 * created by activity_exit_kernel from the activity stack.
 */
void Activity::enterKernel()
{
    requestAccess();
    popStackFrame(false);
}


/**
 * Check to see if the target activity is part of the same
 * activity stack on a thread.
 *
 * @param target The activity to check.
 *
 * @return true if the target is the same as the argument activity
 *         or if the argument activity is a parent activity to
 *         the argument activity due to AttachThread nesting.
 */
bool Activity::isSameActivityStack(Activity *target)
{
    // just compare the thread ids activity is associated with
    return target->isThread(threadIdMethod());
}


/**
 * Get the activity that has the object this one is waiting for.
 *
 * @return The other activity, or OREF_NULL if we are not waiting for an object, or
 *         no activity has it.
 */
Activity *Activity::getWaitedActivity()
{
    if (waitingObject == OREF_NULL)
    {
        return OREF_NULL;
    }
    // there are only a few object types we can wait on.  Each
    // holds the activity that currently holds the lock
    if (isOfClass(Message, waitingObject))
    {
        return ((MessageClass *)waitingObject)->getActivity();
    }
    if (isOfClass(LibraryPackage, waitingObject))
    {
        return ((LibraryPackage *)waitingObject)->getLoadingActivity();
    }
    return ((VariableDictionary *)waitingObject)->getReservingActivity();
}


/**
 * Test whether the thread of this activity is waiting, directly or through
 * other activities, for something that the thread of another one has.
 *
 * @param target The other activity.
 *
 * @return true if this thread cannot go on until the other one does.
 */
bool Activity::isWaitingFor(Activity *target)
{
    Activity *activity = this;
    // a chain longer than this can only be a circular wait of other activities
    for (size_t i = 0; i < MaxWaitChain; i++)
    {
        // the one that waits is the last one nested on its thread
        Activity *top = ActivityManager::findActivity(activity->threadIdMethod());
        activity = (top != OREF_NULL ? top : activity)->getWaitedActivity();
        if (activity == OREF_NULL)
        {
            return false;
        }
        if (target->isSameActivityStack(activity))
        {
            return true;
        }
    }
    return false;
}


/**
 * Check for a circular wait dead lock error
 *
 * @param targetActivity
 *               The target activity.
 */
void Activity::checkDeadLock(Activity *targetActivity)
{
    // are we currently waiting on something?
    if (waitingObject != OREF_NULL)
    {
        Activity *owningActivity = getWaitedActivity();
        // do we have a curcular wait?
        if (owningActivity == targetActivity)
        {
            reportException(Error_Execution_deadlock);
        }
        // if we have an owning activity, have it perform a check also
        if (owningActivity != OREF_NULL)
        {
            owningActivity->checkDeadLock(targetActivity);
        }
    }
}


/**
 * Wait for a new run event to occur
 *
 * @param resource The object we're waiting on (used for deadlock detection)
 */
void Activity::waitReserve(RexxInternalObject *resource)
{
    // Use a dedicated semaphore for scope lock reservation to avoid
    // spurious wake-ups from guardSem, which can be posted by
    // RexxVariable::notify() when a guarded variable changes value.
    // See bug: GUARD ON WHEN allows method to run concurrently.
    reserveSem.reset();
    waitingObject = resource;
    // release the interpreter lock and wait for access.  Don't continue
    // until we get the lock back
    releaseAccess();
    waitForReservePermission();
    requestAccess();
}


/**
 * Wait for a guard post event
 */
void Activity::guardWait()
{
    // we release the access while we are waiting so something
    // can actually run to post the change event.
    releaseAccess();
    waitForGuardPermission();
    requestAccess();
}


/**
 * Post a guard expression wake up notice
 */
void Activity::guardPost()
{
    waitingObject = OREF_NULL;
    guardSem.post();
}


/**
 * Post a scope lock reservation wake up notice.
 * Used by VariableDictionary::release() to wake the next
 * activity waiting to acquire the scope lock.
 */
void Activity::reservePost()
{
    waitingObject = OREF_NULL;
    reserveSem.post();
}


/**
 * Clear a guard expression semaphore in preparation to perform a
 * guard wait
 */
void Activity::guardSet()
{
    guardSem.reset();
}


/**
 * Post an activities run semaphore
 */
void Activity::postDispatch()
{
    runSem.post();
    dispatchPosted = true;
}


/**
 * Kill a running activity,
 *
 * @param conditionObj
 *               The condition object associated with the kill reason.
 */
void Activity::kill(DirectoryClass *conditionObj)
{
    // save the condition object and unwind to the beginning.
    conditionobj = conditionObj;
    throw UnhandledCondition;
}


/**
 * Relinquish to other system processes
 */
void Activity::relinquish()
{
    ActivityManager::relinquish(this);
}

/**
 * Tap the current running activation on this activity to
 * give up control at the next reasonsable boundary.
 */
void Activity::yield()
{
    // Just flag the request.  This is called from a thread other than the one
    // running this activity, so it must NOT follow currentRexxFrame: the owning
    // thread rewrites that pointer in updateFrameMarkers() as it pushes and pops
    // activations, and it is not synchronised with us. Reading it here could hand
    // back a frame that has already been popped, and writing into that frame
    // writes into storage the collector may have handed to another object.
    // The Activity itself is stable, so the request goes here instead, and the
    // run loop picks it up at the next instruction boundary.
    yieldRequested.store(true, std::memory_order_relaxed);
}


/**
 * Tap the current running activation on this activity to halt
 * as soon as possible.
 *
 * @param d      The description string for the halt.
 *
 * @return true if we have an activation to tell to stop, false if the
 *         activity's not really working.
 */
bool Activity::halt(RexxString *d)
{
    // raise the halt condition in the top Rexx frame
    RexxActivation *activation = currentRexxFrame;

    if (activation != NULL)
    {
        // please make it stop :-)  Posted to the activity, not to the frame:
        // the frame may be ending on its own thread meanwhile (this may run on
        // another thread), and a flag in an ended frame is never seen.
        if (haltRequest.load(std::memory_order_acquire))
        {
            return false;                   // one still pending
        }
        haltRequestDescription = d;
        // aimed at the top Rexx frame, as before the request was posted to
        // the activity: native frames above it (a native function, or a
        // COMMAND method that calls HaltThread()) do not count, or a Rexx
        // frame pushed later at their depth (CommandContext~FINISH, the
        // code behind SAY) would take a halt meant for its caller
        haltRequestDepth = activation->getStackFrameDepth();
        haltRequest.store(true, std::memory_order_release);
        return true;
    }
    return true;
}


/**
 * Tap the current running activation to turn on tracing as soon
 * as possible.
 *
 * @param on     Indicates whether we are turning trace on or off.
 *
 * @return true if we have an activation to tell to stop, false if the
 *         activity's not really working.
 */
bool Activity::setTrace(bool on)
{

    RexxActivation *activation = currentRexxFrame;

    if (activation != NULL)
    {
        if (on)
        {

            activation->externalTraceOn();
        }
        else
        {

            activation->externalTraceOff();
        }
        return true;
    }
    return false;
}


/**
 * Release exclusive access to the kernel
 */
void Activity::releaseAccess(bool dispatch)
{
    // make sure we're really the holder on this
    if (ActivityManager::currentActivity == this)
    {
        // reset the numeric settings
        Numerics::setDefaultSettings();
        ActivityManager::releaseAccess(dispatch);
    }
}


/**
 * Acquire exclusive access to the kernel
 */
void Activity::requestAccess()
{
    // try the fast version first
    if (ActivityManager::lockKernelImmediate())
    {
        setupCurrentActivity();
        return;
    }
    // can't get it, go stand in line
    ActivityManager::addWaitingActivity(this, false);
}


/**
 * Acquire priority API exclusive access to the kernel
 */
void Activity::requestApiAccess()
{
    // try the fast version first
    if (ActivityManager::lockKernelImmediate())
    {
        setupCurrentActivity();
        return;
    }
    // indicate we're waiting with priority
    setWaitingForApiAccess();
    // can't get it, go stand in line
    ActivityManager::addWaitingApiActivity(this);
    // and clear that waiting state
    clearWaitingForApiAccess();
}


/**
 * Perform the actual wait for kernel access for this activity;
 */
void Activity::waitForKernel()
{
    // we need to set a semaphore to flag that we are waiting
    // on a semaphore in case there is a Windows message queue recursive
    // reentry.
    waitingOnSemaphore = true;
    ActivityManager::lockKernel();
    waitingOnSemaphore = false;
}


/**
 * Perform final setup for an activity as the current activity.
 * This assumes the kernel lock has already been obtained.
 */
void Activity::setupCurrentActivity()
{
    DispatchSection lock;

    // update the current activity pointer and the global numeric settings.
    ActivityManager::currentActivity = this;
    Numerics::setCurrentSettings(numericSettings);
}

#if defined(ORX_WASM)
// activation-depth distance between native stack probes; see checkStackSpace()
static const size_t wasmProbeStride = 8;
#endif

void Activity::checkStackSpace()
/******************************************************************************/
/* Function:  Make sure there is enough stack space to run a method           */
/******************************************************************************/
{
// Sanitizer builds add substantial per-frame overhead (redzones, shadow state), so the
// recursive-descent parser exhausts this budget while parsing the class definitions during
// image creation, and rexx.img can never be built.  That blocks ASan/TSan/MSan on the
// interpreter entirely.  Skip the check when building under a sanitizer.  See bugs #2076/#1923.
//
// The __has_feature test has to be nested rather than &&-ed onto the line above.  A
// preprocessor still parses the whole #if expression when the left side is false, and a
// compiler without __has_feature turns that identifier into 0, leaving 0(address_sanitizer)
// to be parsed as an expression.  MSVC rejects that outright with C1012.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define ORX_SANITIZER_BUILD
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define ORX_SANITIZER_BUILD
#endif
#endif

#ifdef ORX_SANITIZER_BUILD
    return;
#else
    // note that we use a size_t variable here to get proper alignment
    size_t temp;                          // if checking and there isn't room
    if ((char *)&temp < stackLimit && stackcheck == true)
    {
        reportException(Error_Control_stack_full);
    }
#if defined(ORX_WASM)
    // Under WebAssembly the check above only watches the linear-memory C
    // stack.  The call frames themselves live on the host's native stack
    // (the JS engine's, under Emscripten), which may be much smaller (a few
    // hundred Rexx levels in a browser worker) and, when exhausted, ends the
    // program from outside the interpreter.  The host says when it runs low
    // (orxWasmNativeStackLow(), SysWasmHost.hpp); asking may cost ~20 us
    // (Emscripten's probe), so it is only done each time the
    // activation stack gets wasmProbeStride frames deeper than the deepest
    // depth already found safe: loops at a steady depth never probe.
    if (stackcheck == true && stackFrameDepth >= wasmProbedDepth + wasmProbeStride)
    {
        checkNativeStack();
        wasmProbedDepth = stackFrameDepth;
    }
#endif
#endif
}


#if defined(ORX_WASM)
/**
 * Raise Error 11 if the host's native stack is running low on the current
 * thread (SysWasmHost.hpp; a host that does not say is never low).  Also
 * used directly by recursions that do not push activations (the
 * expression parser and the evaluation of long chains of operators and
 * messages).
 */
void Activity::checkNativeStack()
{
    if (stackcheck == true && orxWasmNativeStackLow != NULL && orxWasmNativeStackLow())
    {
        reportException(Error_Control_stack_full);
    }
}
#endif


/**
 * Retrieve the .local directory for the current activity.
 *
 * @return The .local directory.
 */
DirectoryClass* Activity::getLocal()
{
    // the interpreter instance owns this
    return instance->getLocal();
}


/**
 * Return the activity's thread id.
 *
 * @return
 */
thread_id_t  Activity::threadIdMethod()
{
    return currentThread.getThreadID();
}


/**
 * Determine if Halt or Trace System exits are set
 * and set a flag to indicate this.
 */
void Activity::queryTrcHlt()
{
    clauseExitUsed = false;
    if (isExitEnabled(RXHLT))
    {
        clauseExitUsed = true;
    }
    if (isExitEnabled(RXTRC))
    {
        clauseExitUsed = true;
    }
}


/**
 * Call an individual exit handler.
 *
 * @param activation The activation this is in the context of.
 * @param exitName   The logical name of the handler.
 * @param function   The exit function.
 * @param subfunction
 *                   The exit subfunction.
 * @param exitbuffer The parameter structure for the exit in question.
 *
 * @return The exit handling state.
 */
bool Activity::callExit(RexxActivation *activation,
                        const char *exitName, int function,
                        int subfunction, void *exitbuffer)
{
    ExitHandler &handler = getExitHandler(function);

    int rc = handler.call(this, activation, function, subfunction, exitbuffer);

    // did we get an error situation back?
    if (rc == RXEXIT_RAISE_ERROR || rc < 0)
    {
        // if this is the I/O function, we disable that exit to prevent
        // recursive error conditions.
        if (function == RXSIO)
        {
            disableExit(RXSIO);
        }
        // rais the system service error
        reportException(Error_System_service_service, exitName);
    }
    return rc == RXEXIT_HANDLED;
}


/**
 * Call the initialization exit
 *
 * @param activation The activation context for the top level.
 */
void Activity::callInitializationExit(RexxActivation *activation)
{
    if (isExitEnabled(RXINI))  // is the exit enabled?
    {
        callExit(activation, "RXINI", RXINI, RXINIEXT, NULL);
    }
}


/**
 * Call the termination exit for a top-level program.
 *
 * @param activation The activaiton context.
 */
void Activity::callTerminationExit(RexxActivation *activation)
{
    if (isExitEnabled(RXTER))
    {
        callExit(activation, "RXTER", RXTER, RXTEREXT, NULL);
    }
}


/**
 * Call the sytem I/O exit for say output.
 *
 * @param activation The source activation context.
 * @param sayoutput  The output string.
 *
 * @return The handled/not handled flag.
 */
bool  Activity::callSayExit(RexxActivation *activation, RexxString *sayoutput)
{
    if (isExitEnabled(RXSIO))
    {
        RXSIOSAY_PARM exit_parm;

        sayoutput->toRxstring(exit_parm.rxsio_string);
        return !callExit(activation, "RXSIO", RXSIO, RXSIOSAY, &exit_parm);
    }
    return true;
}


/**
 * Call the trace output I/O exit.
 *
 * @param activation The activation context.
 * @param traceoutput
 *                   The trace line.
 *
 * @return The handled flag.
 */
bool Activity::callTraceExit(RexxActivation *activation, RexxString *traceoutput)
{
    if (isExitEnabled(RXSIO))  // is the exit enabled?
    {
        RXSIOSAY_PARM exit_parm;
        traceoutput->toRxstring(exit_parm.rxsio_string);
        return !callExit(activation, "RXSIO", RXSIO, RXSIOTRC, &exit_parm);
    }
    return true;
}


/**
 * Request input from the terminal input exit.
 *
 * @param activation The activation context.
 * @param inputstring
 *                   The returned intput string.
 *
 * @return The handled indicator.
 */
bool Activity::callTerminalInputExit(RexxActivation *activation, RexxString *&inputstring)
{
    if (isExitEnabled(RXSIO))
    {
        RXSIOTRD_PARM exit_parm;
        char retbuffer[DEFRXSTRING];

        *retbuffer = '\0';
        // we send along an rxstring value for a return result.
        MAKERXSTRING(exit_parm.rxsiotrd_retc, retbuffer, DEFRXSTRING);
        if (!callExit(activation, "RXSIO", RXSIO, RXSIOTRD, &exit_parm))
        {
            return true;
        }
        // process the return value
        inputstring = new_string(exit_parm.rxsiotrd_retc);
        if (exit_parm.rxsiotrd_retc.strptr != retbuffer)
        {
            SystemInterpreter::releaseResultMemory(exit_parm.rxsiotrd_retc.strptr);

        }
        return false;
    }
    return true;
}


/**
 * Retrieve an input string from the debug input exit.
 *
 * @param activation The activation context.
 * @param inputstring
 *                   The retrieved inputstring.
 *
 * @return The handled flag.
 */
bool Activity::callDebugInputExit(RexxActivation *activation, RexxString *&inputstring)
{
    if (isExitEnabled(RXSIO))
    {
        RXSIOTRD_PARM exit_parm;
        char retbuffer[DEFRXSTRING];

        *retbuffer = '\0';
        MAKERXSTRING(exit_parm.rxsiotrd_retc, retbuffer, DEFRXSTRING);
        if (!callExit(activation, "RXSIO", RXSIO, RXSIODTR, &exit_parm))
        {
            return true;
        }
        inputstring = new_string(exit_parm.rxsiotrd_retc);
        if (exit_parm.rxsiotrd_retc.strptr != retbuffer)
        {
            SystemInterpreter::releaseResultMemory(exit_parm.rxsiotrd_retc.strptr);

        }
        return false;
    }
    return true;
}


/**
 * Call the function exit to handle a function call.
 *
 * @param activation The activation context.
 * @param rname      The call target name.
 * @param isFunction true if this is a function call.
 * @param funcresult The returned function result.
 * @param arguments  The array of function arguments.
 * @param argcount   The count of arguments.
 *
 * @return The handled flag.
 */
bool Activity::callFunctionExit(RexxActivation *activation, RexxString *rname, bool isFunction,
                                ProtectedObject &funcresult, RexxObject **arguments, size_t argcount)
{

    if (isExitEnabled(RXFNC))
    {
        RXFNCCAL_PARM exit_parm;
        char retbuffer[DEFRXSTRING];

        // clear the error codes
        exit_parm.rxfnc_flags.rxfferr = 0;
        exit_parm.rxfnc_flags.rxffnfnd = 0;

        // set the call type flag
        exit_parm.rxfnc_flags.rxffsub = isFunction ? 0 : 1;

        // requires a number of rxstring values on output
        exit_parm.rxfnc_namel = (unsigned short)rname->getLength();
        exit_parm.rxfnc_name = rname->getStringData();

        // Get current active queue name
        RexxString *stdqueue = Interpreter::getCurrentQueue();
        exit_parm.rxfnc_que = stdqueue->getStringData();
        exit_parm.rxfnc_quel = (unsigned short)stdqueue->getLength();

        // build an array of RXSTRINGs to hold the arguments
        exit_parm.rxfnc_argc = (unsigned short)argcount;

        // allocate enough memory for all arguments.
        // At least one item needs to be allocated in order to avoid an error
        // in the sysexithandler!
        PCONSTRXSTRING argrxarray = (PCONSTRXSTRING)SystemInterpreter::allocateResultMemory(
            sizeof(CONSTRXSTRING) * std::max((size_t)exit_parm.rxfnc_argc, (size_t)1));
        if (argrxarray == OREF_NULL)
        {
            reportException(Error_System_resources);
        }

        exit_parm.rxfnc_argv = argrxarray;

        for (size_t argindex = 0; argindex < exit_parm.rxfnc_argc; argindex++)
        {
            // classic REXX style interface
            RexxString *temp = (RexxString *)arguments[argindex];
            // all arguments need to be passed as string equivalents
            if (temp != OREF_NULL)
            {
                temp = temp->requestString();
                temp->toRxstring(argrxarray[argindex]);
            }
            // explicitly clear out omitted arguments
            else
            {
                argrxarray[argindex].strlength = 0;
                argrxarray[argindex].strptr = (const char *)NULL;
            }
        }

        MAKERXSTRING(exit_parm.rxfnc_retc, retbuffer, DEFRXSTRING);

        bool wasHandled = callExit(activation, "RXFNC", RXFNC, RXFNCCAL, (void *)&exit_parm);

        // release the argument array
        SystemInterpreter::releaseResultMemory(argrxarray);

        if (!wasHandled)
        {
            return true;
        }

        // test for reported errors first
        if (exit_parm.rxfnc_flags.rxfferr)
        {
            reportException(Error_Incorrect_call_external, rname);
        }
        else if (exit_parm.rxfnc_flags.rxffnfnd)
        {
            reportException(Error_Routine_not_found_name, rname);
        }

        // if not a function call and no return value was given, raise
        // an error
        if (exit_parm.rxfnc_retc.strptr == OREF_NULL && isFunction)
        {
            reportException(Error_Function_no_data_function, rname);
        }

        if (exit_parm.rxfnc_retc.strptr)
        {
            funcresult = new_string(exit_parm.rxfnc_retc);
            if (exit_parm.rxfnc_retc.strptr != retbuffer)
            {
                SystemInterpreter::releaseResultMemory(exit_parm.rxfnc_retc.strptr);
            }
        }
        return false;
    }
    return true;
}


/**
 * Invoke the object-oriented function exit.
 *
 * @param activation The activation context.
 * @param rname      The function name.
 * @param isFunction true if this is a function call.
 * @param funcresult The returned result.
 * @param arguments  The array of arguments.
 * @param argcount   The count of arguments.
 *
 * @return The handled flag.
 */
bool Activity::callObjectFunctionExit(RexxActivation *activation, RexxString *rname,
                                      bool isFunction, ProtectedObject &funcresult, RexxObject **arguments, size_t argcount)
{
    // give the security manager the first pass
    SecurityManager *manager = activation->getEffectiveSecurityManager();
    if (manager != OREF_NULL)
    {
        if (manager->checkFunctionCall(rname, argcount, arguments, funcresult))
        {
            return false;
        }
    }

    if (isExitEnabled(RXOFNC))  // is the exit enabled?
    {
        RXOFNCCAL_PARM exit_parm;
        // error flags are always off
        exit_parm.rxfnc_flags.rxfferr = 0;
        exit_parm.rxfnc_flags.rxffnfnd = 0;

        exit_parm.rxfnc_flags.rxffsub = isFunction ? 0 : 1;

        rname->toRxstring(exit_parm.rxfnc_name);

        // arguments are passed directly
        exit_parm.rxfnc_argc = argcount;
        exit_parm.rxfnc_argv = (RexxObjectPtr *)arguments;
        // no result value
        exit_parm.rxfnc_retc = NULLOBJECT;

        if (!callExit(activation, "RXOFNC", RXOFNC, RXOFNCCAL, (void *)&exit_parm))
        {
            return true;
        }

        // handle the errors
        if (exit_parm.rxfnc_flags.rxfferr)
        {
            reportException(Error_Incorrect_call_external, rname);
        }
        else if (exit_parm.rxfnc_flags.rxffnfnd)
        {
            reportException(Error_Routine_not_found_name, rname);
        }
        if (exit_parm.rxfnc_retc == NULLOBJECT && isFunction)
        {
            reportException(Error_Function_no_data_function, rname);
        }

        // set the function result back
        funcresult = (RexxObject *)exit_parm.rxfnc_retc;
        return false;
    }
    return true;
}


/**
 * Call the scripting function exit.  this is the very
 * last step in external call lookups.
 *
 * @param activation The activation context.
 * @param rname      The call name.
 * @param isFunction true if this is a function call, false for
 *                   a routine.
 * @param funcresult The returned result.
 * @param arguments  The function arguments.
 * @param argcount   The argument count.
 *
 * @return The handled flag.
 */
bool Activity::callScriptingExit(RexxActivation *activation, RexxString *rname,
                                 bool isFunction, ProtectedObject &funcresult, RexxObject **arguments, size_t argcount)
{
    if (isExitEnabled(RXEXF))
    {
        RXEXFCAL_PARM exit_parm;

        exit_parm.rxfnc_flags.rxfferr = 0;
        exit_parm.rxfnc_flags.rxffnfnd = 0;

        exit_parm.rxfnc_flags.rxffsub = isFunction ? 0 : 1;

        rname->toRxstring(exit_parm.rxfnc_name);

        // this also passes arguments as is
        exit_parm.rxfnc_argc = argcount;
        exit_parm.rxfnc_argv = (RexxObjectPtr *)arguments;
        exit_parm.rxfnc_retc = NULLOBJECT;

        if (!callExit(activation, "RXEXF", RXEXF, RXEXFCAL, (void *)&exit_parm))
        {
            return true;
        }

        if (exit_parm.rxfnc_flags.rxfferr)
        {
            reportException(Error_Incorrect_call_external, rname);
        }
        else if (exit_parm.rxfnc_flags.rxffnfnd)
        {
            reportException(Error_Routine_not_found_name, rname);
        }
        if (exit_parm.rxfnc_retc == NULLOBJECT && isFunction)
        {
            reportException(Error_Function_no_data_function, rname);
        }

        // set the function result back
        funcresult = (RexxObject *)exit_parm.rxfnc_retc;
        return false;
    }
    return true;
}


/**
 * Call the command exit.
 *
 * @param activation The activaton context.
 * @param address    The current address environment
 * @param command    The string command.
 * @param result     The command result.
 * @param condition  any raised condition.
 *
 * @return The handled flag.
 */
bool Activity::callCommandExit(RexxActivation *activation, RexxString *address, RexxString *command, ProtectedObject &result, ProtectedObject &condition)
{
    // give the security manager the first pass
    SecurityManager *manager = activation->getEffectiveSecurityManager();
    if (manager != OREF_NULL)
    {
        if (manager->checkCommand(this, address, command, result, condition))
        {
            return false;
        }
    }

    if (isExitEnabled(RXCMD))
    {
        RXCMDHST_PARM exit_parm;
        char          retbuffer[DEFRXSTRING];

        // clear error flags
        exit_parm.rxcmd_flags.rxfcfail = 0;
        exit_parm.rxcmd_flags.rxfcerr = 0;

        exit_parm.rxcmd_addressl = (unsigned short)address->getLength();
        exit_parm.rxcmd_address = address->getStringData();

        command->toRxstring(exit_parm.rxcmd_command);

        // we have no DLL support
        exit_parm.rxcmd_dll = NULL;
        exit_parm.rxcmd_dll_len = 0;

        MAKERXSTRING(exit_parm.rxcmd_retc, retbuffer, DEFRXSTRING);

        if (!callExit(activation, "RXCMD", RXCMD, RXCMDHST, (void *)&exit_parm))
        {
            return true;
        }
        // handle the failure conditions
        if (exit_parm.rxcmd_flags.rxfcfail)
        {
            // raise the condition when things are done
            condition = createConditionObject(GlobalNames::FAILURE, (RexxObject *)result, command, OREF_NULL, OREF_NULL);
        }

        else if (exit_parm.rxcmd_flags.rxfcerr)
        {
            // raise the condition when things are done
            condition = createConditionObject(GlobalNames::ERRORNAME, (RexxObject *)result, command, OREF_NULL, OREF_NULL);
        }

        // get the return code string
        result = new_string(exit_parm.rxcmd_retc);
        if (exit_parm.rxcmd_retc.strptr != retbuffer)
        {
            SystemInterpreter::releaseResultMemory(exit_parm.rxcmd_retc.strptr);
        }
        return false;
    }
    return true;
}


/**
 * Pull a string from the queue input exit.
 *
 * @param activation The activation context.
 * @param inputstring
 *                   The returned input string.
 *
 * @return The handled flag.
 */
bool  Activity::callPullExit(RexxActivation *activation, RexxString *&inputstring)
{
    if (isExitEnabled(RXMSQ))
    {
        RXMSQPLL_PARM exit_parm;
        char          retbuffer[DEFRXSTRING];


        MAKERXSTRING(exit_parm.rxmsq_retc, retbuffer, DEFRXSTRING);

        if (!callExit(activation, "RXMSQ", RXMSQ, RXMSQPLL, (void *)&exit_parm))
        {
            return true;
        }
        // if nothing returned, return .nil to indicate this is an empty stack
        if (exit_parm.rxmsq_retc.strptr == NULL)
        {
            inputstring = (RexxString *)TheNilObject;
        }
        else
        {
            inputstring = new_string(exit_parm.rxmsq_retc);
            if (exit_parm.rxmsq_retc.strptr != retbuffer)
            {
                SystemInterpreter::releaseResultMemory(exit_parm.rxmsq_retc.strptr);
            }
        }
        return false;
    }
    return true;
}

/**
 * Handle a push or queue operation via a system exit.
 *
 * @param activation The activation context.
 * @param outputString The string to push
 * @param lifo_flag  The queuing order flag.
 *
 * @return The handled flag.
 */
bool  Activity::callPushExit(RexxActivation *activation, RexxString *outputString, QueueOrder lifo_flag)
{
    if (isExitEnabled(RXMSQ))
    {
        RXMSQPSH_PARM exit_parm;

        exit_parm.rxmsq_flags.rxfmlifo = lifo_flag == QUEUE_LIFO;

        outputString->toRxstring(exit_parm.rxmsq_value);

        return !callExit(activation, "RXMSQ", RXMSQ, RXMSQPSH, (void *)&exit_parm);
    }
    return true;
}


/**
 * Retrieve the queue size via an exit.
 *
 * @param activation The activation context
 * @param returnsize The returned size.
 *
 * @return The handled flag.
 */
bool  Activity::callQueueSizeExit(RexxActivation *activation, RexxInteger *&returnsize)
{
    if (isExitEnabled(RXMSQ))
    {
        RXMSQSIZ_PARM exit_parm;

        if (!callExit(activation, "RXMSQ", RXMSQ, RXMSQSIZ, (void *)&exit_parm))
        {
            return true;
        }
        // return the size as an integer object
        returnsize = new_integer(exit_parm.rxmsq_size);
        return false;
    }
    return true;
}


/**
 * Call the system exit indicating a queue name change.
 *
 * @param activation The activation context.
 * @param inputstring
 *                   The new queue name (can also be a return value).
 *
 * @return The handled flag.
 */
bool  Activity::callQueueNameExit(RexxActivation *activation, RexxString *&inputstring)
{
    if (isExitEnabled(RXMSQ))
    {
        RXMSQNAM_PARM exit_parm;
        char          retbuffer[DEFRXSTRING];

        // we pass the name in the result buffer
        MAKERXSTRING(exit_parm.rxmsq_name, retbuffer, inputstring->getLength());
        memcpy(exit_parm.rxmsq_name.strptr, inputstring->getStringData(), inputstring->getLength());

        if (!callExit(activation, "RXMSQ", RXMSQ, RXMSQNAM, (void *)&exit_parm))
        {
            return true;
        }

        inputstring = new_string(exit_parm.rxmsq_name);
        if (exit_parm.rxmsq_name.strptr != retbuffer)
        {
            SystemInterpreter::releaseResultMemory(exit_parm.rxmsq_name.strptr);
        }
        return false;
    }
    return true;
}


/**
 * Call the external handler to test for a halt condition.
 *
 * @param activation The activation context.
 *
 * @return The handled flag.
 */
bool Activity::callHaltTestExit(RexxActivation *activation)
{
    if (isExitEnabled(RXHLT))
    {
        RXHLTTST_PARM exit_parm;

        exit_parm.rxhlt_flags.rxfhhalt = 0;

        if (!callExit(activation, "RXHLT", RXHLT, RXHLTTST, (void *)&exit_parm))
        {
            return true;
        }

        // if halt was requested, signal that in the activation.
        if (exit_parm.rxhlt_flags.rxfhhalt == 1)
        {
            activation->halt(OREF_NULL);
        }
        return false;
    }
    return true;
}


/**
 * Call the halt exit to clear the halt condition after
 * it has been acknowledged.
 *
 * @param activation The activation context.
 *
 * @return The handled flag.
 */
bool Activity::callHaltClearExit(RexxActivation *activation)
{
    if (isExitEnabled(RXHLT))
    {
        RXHLTTST_PARM exit_parm;

        // this handler really only has an effect on the exit implementer.
        return !callExit(activation, "RXHLT", RXHLT, RXHLTCLR, (void *)&exit_parm);
    }
    return true;
}


/**
 * Call the trace exit checking for a change in trace setting.
 *
 * @param activation The activation context.
 * @param currentsetting
 *                   The current trace setting.
 *
 * @return The handled flag.
 */
bool  Activity::callTraceTestExit(RexxActivation *activation, bool currentsetting)
{
    if (isExitEnabled(RXTRC))  // is the exit enabled?
    {
        RXTRCTST_PARM exit_parm;

        exit_parm.rxtrc_flags.rxftrace = 0;

        if (!callExit(activation, "RXTRC", RXTRC, RXTRCTST, (void *)&exit_parm))
        {
            return true;
        }

        // has the trace setting changed from off to on?
        if (!currentsetting && (exit_parm.rxtrc_flags.rxftrace == 1))
        {
            activation->externalTraceOn();
            return false;
        }
        // this could also be a change from on to off
        else if (currentsetting &&  (exit_parm.rxtrc_flags.rxftrace != 1))
        {
            activation->externalTraceOff();
            return false;
        }
    }
    return true;
}


/**
 * Call the NOVALUE exit to see if the exit handler can provide
 * a new value.
 *
 * @param activation The activation context.
 * @param variableName
 *                   The name of the variable.
 * @param value      The returned value if handled.
 *
 * @return The handled flag.
 */
bool Activity::callNovalueExit(RexxActivation *activation, RexxString *variableName, RexxObject *&value)
{
    if (isExitEnabled(RXNOVAL))
    {
        RXVARNOVALUE_PARM exit_parm;

        // the name is passed as a RexxStringObject
        exit_parm.variable_name = (RexxStringObject)variableName;
        // the value is returned as an object
        exit_parm.value = NULLOBJECT;

        if (callExit(activation, "RXNOVAL", RXNOVAL, RXNOVALCALL, (void *)&exit_parm))
        {
            value = (RexxObject *)exit_parm.value;
            return false;
        }
    }
    return true;
}


/**
 * Call the VALUE() bif exit.
 *
 * @param activation The current activation context.
 * @param selector   The value variable pool selector.
 * @param variableName
 *                   The name of the variable.
 * @param newValue   A potential new value.
 * @param value      The returned old value.
 *
 * @return The handled flag.
 */
bool Activity::callValueExit(RexxActivation *activation, RexxString *selector, RexxString *variableName,
                             RexxObject *newValue, ProtectedObject &value)
{
    if (isExitEnabled(RXVALUE))         // is the exit enabled?
    {
        RXVALCALL_PARM exit_parm;

        // copy the selector and variable parts
        exit_parm.selector = (RexxStringObject)selector;
        exit_parm.variable_name = (RexxStringObject)variableName;

        // the value is returned as an object, and the old value is
        // also passed that way
        exit_parm.value = (RexxObjectPtr)newValue;
        if (callExit(activation, "RXVALUE", RXVALUE, RXVALUECALL, (void *)&exit_parm))
        {
            value = (RexxObject *)exit_parm.value;
            return false;
        }
    }
    return true;
}


/**
 * Retrieve the current security manager instance.
 *
 * @return the security manager instance in effect for the
 *         activity.
 */
SecurityManager* Activity::getEffectiveSecurityManager()
{
    // get the security manager for the top stack frame. If there is none defined, default to
    // ghe global security manager.
    SecurityManager *manager = topStackFrame->getSecurityManager();

    if (manager != OREF_NULL)
    {
        return manager;
    }

    // return the manager from the instance
    return instance->getSecurityManager();
}


/**
 * Return the security manager in effect for this instance.
 *
 * @return The globally defined security manager.
 */
SecurityManager* Activity::getInstanceSecurityManager()
{
    // return the manager from the instance
    return instance->getSecurityManager();
}


/**
 * Sends a trace line to the .traceoutput target.
 */
class TraceOutputInvoker : public TrapInvoker
{
 public:
    TraceOutputInvoker(RexxObject *s, RexxObject *l) : stream(s), line(l) { }

    void invoke() override
    {
        ProtectedObject result;
        stream->sendMessage(GlobalNames::LINEOUT, line, result);
    }

 private:
    RexxObject *stream;
    RexxObject *line;
};


/**
 * Runs a TraceOutputInvoker, trapping the errors it raises (not
 * the other conditions, which behave as they did).
 */
class TraceOutputDispatcher : public ConditionTrappingDispatcher
{
 public:
    TraceOutputDispatcher(TrapInvoker &t) : ConditionTrappingDispatcher(t) { }

    bool trapConditions() override { return false; }
};


/**
 * Write out a line of trace output.
 *
 * @param activation The current activation context.
 * @param line       The output line
 */
void Activity::traceOutput(RexxActivation *activation, RexxString *line, StringTable *traceObject)
{
#if defined(ORX_WASM)
    OutputMark traceMark(0, 1);
#endif

    if (callTraceExit(activation, line))
    {
        // if in profiling mode we only let collect the traceObjects,
        // we do not output the traceLine if currently in profiling mode
        RexxObject *option = (RexxString *) traceObject->get(GlobalNames::OPTION); // the entry may be missing
        if (option && ((RexxString *) option)->getStringData()[0] == 'P')
            return;

        RexxObject *stream = getLocalEnvironment(GlobalNames::TRACEOUTPUT);

        // The .traceoutput target may be traced itself (a TRACE instruction in
        // its methods, ::OPTIONS TRACE in their package): every line it writes
        // would produce more trace lines, recursively, until the C stack runs
        // out (bug #1871).  So trace lines produced while we are sending one
        // to the target don't go to the target, but straight to the console.
        if (stream != OREF_NULL && stream != TheNilObject && !sendingTraceOutput && !(displayingCondition && traceTargetFailed))
        {
            // the target can raise an error: it has no LINEOUT, or its LINEOUT
            // fails.  The error is trapped in a native activation of its own,
            // so that it unwinds only the frames of the LINEOUT call: a
            // catch here would leave the frames between the target and the
            // activation the error was thrown to on the stack
            Protected<DirectoryClass> failure;
            {
                FlagSetter sending(sendingTraceOutput);
                TraceOutputInvoker invoker(stream, traceObject);
                TraceOutputDispatcher dispatcher(invoker);
                run(dispatcher);
                failure = dispatcher.getCondition();
            }
            if (!failure.isNull())
            {
                Protected<RexxString> line = traceObject->requestString();
                lineOut(line); // don't lose the data!
                // and raise the error here, where the trace line came from,
                // unless we are displaying an error: that one goes through
                // the .traceoutput target too, and would fail again, so the
                // rest of it goes to the console
                if (displayingCondition)
                {
                    traceTargetFailed = true;
                }
                else
                {
                    raiseConditionObject(failure);
                }
            }
        }
        // could not find the target, but don't lose the data!
        else
        {
            Protected<RexxString> line = traceObject->requestString();
            lineOut(line); // don't lose the data!
        }
    }
}

/**
 * Write out a line of say output
 *
 * @param activation The current activation context.
 * @param line       The output line.
 */
void Activity::sayOutput(RexxActivation *activation, RexxString *line)
{
    if (callSayExit(activation, line))
    {
        // say output goes to .output
        RexxObject *stream = getLocalEnvironment(GlobalNames::OUTPUT);
        if (stream != OREF_NULL && stream != TheNilObject)
        {
            ProtectedObject result;
            stream->sendMessage(GlobalNames::SAY, line, result);
        }
        else
        {
            lineOut(line);
        }
    }
}


/**
 * Read a line of interactive debug.
 *
 * @param activation The activation context.
 *
 * @return The debug input string.
 */
RexxString* Activity::traceInput(RexxActivation *activation)
{
    RexxString *value;
#if defined(ORX_WASM)
    OutputMark debugMark(1, 1);
#endif

    if (callDebugInputExit(activation, value))
    {
        // .debuginput is used for the debug read
        RexxObject *stream = getLocalEnvironment(GlobalNames::DEBUGINPUT);
        if (stream != OREF_NULL)
        {
            ProtectedObject result;
            // the LINEIN of .debuginput can be Rexx code that runs under
            // interactive trace itself: its debug pauses would read from
            // .debuginput again, recursively, until the C stack runs out.
            // While a line is being read, debug pauses are skipped (see
            // RexxActivation::doDebugPause())
            RexxObject *line;
            {
                FlagSetter reading(readingDebugInput);
                line = stream->sendMessage(GlobalNames::LINEIN, result);
            }
            // use a null string if we get .nil or no value back (LINEIN
            // can be a Rexx method that ends with a plain RETURN); anything
            // else is used through its string value
            value = (line == OREF_NULL || line == TheNilObject) ? GlobalNames::NULLSTRING : line->requestString();
        }
        else
        {
            // just use a null string if nothing is set up.
            value = GlobalNames::NULLSTRING;
        }
    }
    return value;
}


/**
 * Read a line for the pull instruction.
 *
 * @param activation The activation context.
 *
 * @return The read input string.
 */
RexxString* Activity::pullInput(RexxActivation *activation)
{
    RexxString *value;

    if (callPullExit(activation, value))
    {
        // we handle both the queue and I/O parts here
        RexxObject *stream = getLocalEnvironment(GlobalNames::STDQUE);
        // read from the rexx queue first
        if (stream != OREF_NULL)
        {
            ProtectedObject result;
            RexxObject *line = stream->sendMessage(GlobalNames::PULL, result);
            // if we don't get anything from the queue (.nil, or no value
            // from a PULL that is a Rexx method), try again from linein
            value = (line == OREF_NULL || line == TheNilObject) ? lineIn(activation) : line->requestString();
        }
        // no queue object: the same as an empty queue
        else
        {
            value = lineIn(activation);
        }
    }
    return value;
}


/**
 * Write a line to the real default output stream.
 *
 * @param line   The line to write.
 *
 * @return Returns the residual count of 0 as an integer.
 */
RexxObject* Activity::lineOut(RexxString *line)
{
    size_t length = line->getLength();
    const char *data = line->getStringData();
    // not printf(): it would stop at a null character
    fwrite(data, 1, length, stdout);
    fputs(line_end, stdout);
    return IntegerZero;
}


/**
 * Read a line from the input stream.
 *
 * @param activation The activation context.
 *
 * @return The input string.
 */
RexxString* Activity::lineIn(RexxActivation *activation)
{
    RexxString *value;

    if (callTerminalInputExit(activation, value))
    {
        // by default, we read from .INPUT
        RexxObject *stream = getLocalEnvironment(GlobalNames::INPUT);
        if (stream != OREF_NULL)
        {
            ProtectedObject result;
            // read using the LINEIN method; .nil or no value is a null string
            RexxObject *line = stream->sendMessage(GlobalNames::LINEIN, result);
            value = (line == OREF_NULL || line == TheNilObject) ? GlobalNames::NULLSTRING : line->requestString();
        }
        else
        {
            value = GlobalNames::NULLSTRING;
        }
    }
    return value;
}


/**
 * Write a line to the current output queue.
 *
 * @param activation The current activation context.
 * @param line       The line to push/queue
 * @param order      The queuing order.
 */
void Activity::queue(RexxActivation *activation, RexxString *line, QueueOrder order)
{
    if (callPushExit(activation, line, order))
    {
        // we use the current queue object as the target
        RexxObject *targetQueue = getLocalEnvironment(GlobalNames::STDQUE);
        if (targetQueue != OREF_NULL)
        {
            ProtectedObject result;
            if (order == QUEUE_LIFO)
            {
                targetQueue->sendMessage(GlobalNames::PUSH, line, result);
            }
            else
            {
                targetQueue->sendMessage(GlobalNames::QUEUE, line, result);
            }
        }
    }
}


/**
 * Mark this FREE activity for termination.  Set its exit flag to 1
 * and POST its run semaphore.
 */
void  Activity::terminatePoolActivity()
{
    exit = true;
    runSem.post();
}


/**
 * Run a task that needs to enter the interpreter on a thread.
 * The activity will set up the root activation and run the
 * task under that context to ensure proper error handling and
 * kernel access.
 *
 * @param target The dispatcher object that implements the call out.
 */
void Activity::run(ActivityDispatcher &target)
{
    // we unwind to the current activation depth on termination.
    size_t  startDepth;

    // update the stack base
    stackLimit = currentThread.getStackBase() + errorRecoveryStack;
#if defined(ORX_WASM)
    wasmProbedDepth = 0;
#endif

    // get a new random seed
    generateRandomNumberSeed();
    startDepth = stackFrameDepth;
    // create the base marker
    createNewActivationStack();

    // save the actitivation level in case there's an error unwind for an unhandled
    // exception;
    size_t activityLevel = getActivationLevel();
    // create a new native activation
    NativeActivation *newNActa = ActivityManager::newNativeActivation(this);
    pushStackFrame(newNActa);            /* push it on the activity stack     */
    // a non-SYNTAX condition RAISEd by the code we run (see
    // NativeActivation::trapRaised()), for the API caller
    ProtectedObject calleeCondition;

    try
    {
        // go run the target under the new activation
        newNActa->run(target);
        calleeCondition = newNActa->getCalleeConditionInfo();
    }
    catch (ActivityException)
    {
        // if we're not the current kernel holder when things return, make sure we
        // get the lock before we continue
        if (ActivityManager::currentActivity != this)
        {
            requestAccess();
        }

        // now do error processing
        wholenumber_t rc = error();
        target.handleError(rc, conditionobj);
    }

    // make sure we get restored to the same base activation level.
    restoreActivationLevel(activityLevel);
    // give uninit objects a chance to run
    memoryObject.checkUninitQueue();
    // unwind to the same stack depth as the start, removing all new entries
    unwindToDepth(startDepth);
    // a HALT requested of a frame of the code we ran, and never taken, ends with
    // it: it must not halt the next code run on this activity
    clearHaltRequest();
    // if a condition occurred, make sure we inject this into the API-level
    // native activation so the caller can check to see if an error occurred.
    if (target.conditionData != OREF_NULL)
    {
        getApiContext()->setConditionInfo(target.conditionData);
    }
    else if ((RexxObject *)calleeCondition != OREF_NULL && isOfClass(NativeActivation, topStackFrame))
    {
        getApiContext()->setCalleeConditionInfo((DirectoryClass *)(RexxObject *)calleeCondition);
    }
    // make sure we clear this from the activity
    clearCurrentCondition();
}


/**
 * Run a task under the context of an activity.  This will be
 * a task that calls out from the interpreter, which the
 * kernel lock released during the call.
 *
 * @param target The dispatcher object that implements the call out.
 */
void Activity::run(CallbackDispatcher &target)
{
    // create new activation frame using the current Rexx frame (which can be null, but
    // is not likely to be).  A command forwarded by a handler written in Rexx
    // runs as if called from the code that issued it (its variables).
    RexxActivation *parent = callbackParent != OREF_NULL ? callbackParent : currentRexxFrame;
    callbackParent = OREF_NULL;
    NativeActivation *new_activation = ActivityManager::newNativeActivation(this, parent);
    // this becomes the new top activation.  We also turn on the variable pool for
    // this situation.
    pushStackFrame(new_activation);
    new_activation->enableVariablepool();

    // go run this
    new_activation->run(target);
    popStackFrame(new_activation);
}


/**
 * Run a task under the context of an activity.  This will be
 * a task that runs with a nested error trapping without
 * releasing the kernel lock.
 *
 * @param target The dispatcher object that implements the call out.
 */
void Activity::run(TrappingDispatcher &target)
{
    // create new activation frame using the current Rexx frame (which can be null, but
    // is not likely to be).
    NativeActivation *new_activation = ActivityManager::newNativeActivation(this, currentRexxFrame);
    // this becomes the new top activation.
    pushStackFrame(new_activation);
    // go run this
    new_activation->run(target);
    // and pop the activation when we're done.
    popStackFrame(new_activation);
}


/**
 * Inherit all activity-specific settings from a parent activity.
 *
 * @param parent The source of the setting information.
 */
void Activity::inheritSettings(Activity *parent)
{
    clauseExitUsed = parent->clauseExitUsed;
}


/**
 * Set up a method context for use before a call out.
 *
 * @param context The method context to initialize.
 * @param owner   The native activation that owns this context.
 */
void Activity::createMethodContext(MethodContext &context, NativeActivation *owner)
{
    // hook this up with the activity
    context.threadContext.threadContext = &threadContext.threadContext;
    context.threadContext.functions = &methodContextFunctions;
    context.context = owner;
}


/**
 * Set up a call context for use before a call out.
 *
 * @param context The method context to initialize.
 * @param owner   The native activation that owns this context.
 */
void Activity::createCallContext(CallContext &context, NativeActivation *owner)
{
    // hook this up with the activity
    context.threadContext.threadContext = &threadContext.threadContext;
    context.threadContext.functions = &callContextFunctions;
    context.context = owner;
}


/**
 * Set up an exit  context for use before a call out.
 *
 * @param context The method context to initialize.
 * @param owner   The native activation that owns this context.
 */
void Activity::createExitContext(ExitContext &context, NativeActivation *owner)
{
    // hook this up with the activity
    context.threadContext.threadContext = &threadContext.threadContext;
    context.threadContext.functions = &exitContextFunctions;
    context.context = owner;
}


/**
 * Set up an exit context for use with a I/O redirection command
 *
 * @param context The method context to initialize.
 * @param owner   The native activation that owns this context.
 */
void Activity::createRedirectorContext(RedirectorContext &context, NativeActivation *owner)
{
    // This is handed out to the calling code rather than being
    // a straight up context
    context.redirectorContext.functions = &ioRedirectorContextFunctions;
    // The redirectory does not have an exposed thread context, so we need to
    // make a direct hookup.
    context.activity = this;
    context.context = owner;
}


/**
 * Resolve a program using the activity context information.
 *
 * @param name   The name we're interested in.
 * @param dir    A parent directory to use as part of the search.
 * @param ext    Any parent extension name.
 * @param type   The resolve type, RESOLVE_DEFAULT or RESOLVE_REQUIRES.
 *
 * @return The fully resolved file name, if it exists.  Returns OREF_NULL for
 *         non-located files.
 */
RexxString *Activity::resolveProgramName(RexxString *name, RexxString *dir, RexxString *ext, ResolveType type)
{
    return instance->resolveProgramName(name, dir, ext, type);
}


/**
 * Retrieve a value from the instance local environment.
 *
 * @param name   The name of the .local object.
 *
 * @return The object stored at the given name.
 */
RexxObject *Activity::getLocalEnvironment(RexxString *name)
{
    return instance->getLocalEnvironment(name);
}


/**
 * Resolve a command handler from the interpreter
 * instance.
 *
 * @param name   The name of the command environment.
 *
 * @return A configured command environment, or OREF_NULL if the
 *         target environment is not found.
 */
CommandHandler *Activity::resolveCommandHandler(RexxString *name)
{
    return instance->resolveCommandHandler(name);
}


/**
 * Validate that an API call is occuring on the correct thread.
 */
void Activity::validateThread()
{
    if (!currentThread.validateThread())
    {
        reportException(Error_Execution_invalid_thread);
    }
}


/**
 * Get the name of the last message invocation.
 *
 * @return The last message name.
 */
RexxString* Activity::getLastMessageName()
{
    return activationFrames->messageName();
}


/**
 * Register this mutex with the activity as being held.
 *
 * @param sem    the semaphore to add
 */
void Activity::addMutex(MutexSemaphoreClass *sem)
{
    if (heldMutexes == OREF_NULL)
    {
        heldMutexes = new_identity_table();
    }
    heldMutexes->put(sem, sem);
}


/**
 * Remove a mutex from the activity held list
 *
 * @param sem    the semaphore to remove
 */
void Activity::removeMutex(MutexSemaphoreClass *sem)
{
    // if we don't have a mutex table or this semaphore does not appear
    // in our table, then it is probably owned by a a nested activity. Pass
    // this request along to the pushed down activity
    if (heldMutexes != OREF_NULL && heldMutexes->hasIndex(sem))
    {
        heldMutexes->remove(sem);
    }
    else if (nestedActivity != OREF_NULL)
    {
        nestedActivity->removeMutex(sem);
    }
}


/**
 * Cleanup any held mutexes on activity termination.
 */
void Activity::cleanupMutexes()
{
    if (heldMutexes != OREF_NULL)
    {
        Protected<ArrayClass> semaphores = heldMutexes->allIndexes();
        for (size_t i = 1; i <= semaphores->items(); i++)
        {
            MutexSemaphoreClass *mutex = (MutexSemaphoreClass *)semaphores->get(i);
            // release the semaphore until we get a failure so the nesting is unwound.
            mutex->forceLockRelease();
        }

        // clear out the mutex list.
        heldMutexes->empty();
        heldMutexes = OREF_NULL;
    }
}

/**
 * Check for a circular requires reference and raise an error if it occurs.
 *
 * @param name   The name of the requires files
 */
void Activity::checkRequires(RexxString *name)
{
    // if this is in the list of currently loading requires files, reject the second load
    if (requiresTable->hasIndex(name))
    {
        reportException(Error_Execution_circular_requires, name);
    }
}


/**
 * Report a bad argument of a built-in function, when the check was
 * delegated to the method that implements the function.  Does nothing
 * (and the caller raises its method error) unless that function is
 * running and its frame is the top one.
 *
 * @param error  The 40.xxx error: one that takes the function name, the
 *               argument position and, unless value is NULL, the value.
 * @param methodPosition
 *               The argument position for the method.
 * @param value  The bad value (NULL for a missing argument).
 */
void Activity::builtinArgumentError(RexxErrorCodes error, size_t methodPosition, RexxObject *value)
{
    if (!inBuiltinFunction())
    {
        return;
    }
    // the function's target is not a method argument: the method's arguments
    // are the function's, skipping the target
    wholenumber_t position = methodPosition < builtinTarget ? methodPosition : methodPosition + 1;
    if (value == OREF_NULL)
    {
        reportException(error, builtinName, position);
    }
    reportException(error, builtinName, position, value);
}


/**
 * Report a bad option of a built-in function (40.904), when the check was
 * delegated to the method that implements it.  Does nothing unless that
 * function is running and its frame is the top one.
 *
 * @param methodPosition
 *                The argument position for the method.
 * @param options The valid options.
 * @param value   The bad option.
 */
void Activity::builtinOptionError(size_t methodPosition, const char *options, RexxObject *value)
{
    if (!inBuiltinFunction())
    {
        return;
    }
    wholenumber_t position = methodPosition < builtinTarget ? methodPosition : methodPosition + 1;
    reportException(Error_Incorrect_call_list, builtinName, new_integer(position), options, value);
}


/**
 * Report a bad target of a built-in function (ABS("A")), when the check
 * was delegated to the method that implements it.  Does nothing unless that
 * function is running and its frame is the top one.
 *
 * @param error  The 40.xxx error (function name, position, value).
 * @param value  The bad value.
 */
void Activity::builtinTargetError(RexxErrorCodes error, RexxObject *value)
{
    if (!inBuiltinFunction())
    {
        return;
    }
    reportException(error, builtinName, (wholenumber_t)builtinTarget, value);
}


// the free-standing forms, for the argument helpers (see ActivityManager.hpp)
void builtinArgumentError(RexxErrorCodes error, size_t methodPosition, RexxObject *value)
{
    ActivityManager::currentActivity.load()->builtinArgumentError(error, methodPosition, value);
}

void builtinOptionError(size_t methodPosition, const char *options, RexxObject *value)
{
    ActivityManager::currentActivity.load()->builtinOptionError(methodPosition, options, value);
}

void builtinTargetError(RexxErrorCodes error, RexxObject *value)
{
    ActivityManager::currentActivity.load()->builtinTargetError(error, value);
}
