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
/*****************************************************************************/
/*                                                                           */
/* Main interpreter control.  This is the preferred location for all         */
/* platform independent global variables.                                    */
/* The interpreter does not instantiate an instance of this                  */
/* class, so most variables and methods should be static.                    */
/*                                                                           */
/*****************************************************************************/

#include "Interpreter.hpp"
#include "ActivityManager.hpp"
#include "QueueClass.hpp"
#include "SystemInterpreter.hpp"
#include "InterpreterInstance.hpp"
#include "DirectoryClass.hpp"
#include "ProtectedObject.hpp"
#include "RexxInternalApis.h"
#include "PackageManager.hpp"
#include "PackageClass.hpp"
#if defined(ORX_WASM)
#include "SysFileSystem.hpp"
#endif
#include "RexxInternalApis.h"

#include <stdio.h>


/**
 * The global resource lock.
 *
 * This is deliberately a function-local static rather than a namespace-scope
 * object.  createLocks() is reached from _rexx_init(), which is an ELF
 * constructor, and the order of that constructor relative to the dynamic
 * initializers of other translation units is fixed only by link order.  With a
 * namespace-scope object this file's initializers ran *after* _rexx_init(), so
 * the SysMutex default constructor set created back to false immediately after
 * create() had set it to true.  request() then returned false for the rest of
 * the process and every ResourceSection silently guarded nothing.
 *
 * A function-local static is initialized on first use, so the order cannot
 * invert.  The first use is on the startup thread, before any activity exists.
 *
 * See bug #2078.
 */
SysMutex &Interpreter::resourceLock()
{
    static SysMutex theLock;
    return theLock;
}


/**
 * The startup lock, which serializes the one-time bootstrap in
 * startInterpreter().  A function-local static for the same reason as the
 * resource lock (bug #2078).  See bug #2079.
 */
SysMutex &Interpreter::startupLock()
{
    static SysMutex theLock;
    return theLock;
}


/**
 * The semaphore on which threads wait to create an instance while another one
 * unloads the libraries.  A function-local static, as above.
 */
SysSemaphore &Interpreter::unloadedSemaphore()
{
    static SysSemaphore theSem;
    return theSem;
}

bool Interpreter::unloadingLibraries = false;
thread_id_t Interpreter::unloadingThread;
size_t Interpreter::startingInstances = 0;

QueueClass *Interpreter::interpreterInstances = OREF_NULL;

// the local server object
RexxObject *Interpreter::localServer = OREF_NULL;

// the interpreter active state flag
std::atomic<bool> Interpreter::active(false);

// the interpreter languageLevel as a string
char *Interpreter::languageLevel=NULL;  // set by getLanguageLevelString(), originally in Version.cpp


// exit return codes.
const int RC_OK         = 0;
const int RC_LOGIC_ERROR  = 2;

/**
 * Initialize the interpreter subsystem.
 */
void Interpreter::init()
{
    interpreterInstances = new_queue();
}


/** Create and return a const char* version string (to replace the static definition in Version.cpp).
 * @return a const char* version string
*/
const char *Interpreter::getLanguageLevelString()
{
    if (languageLevel==NULL)
    {
        languageLevel = new char[8];
        snprintf(languageLevel, 8, "%d.%02d",
          (REXX_CURRENT_LANGUAGE_LEVEL & 0x0000FF00) >> 8,
           REXX_CURRENT_LANGUAGE_LEVEL & 0x000000FF
          );
    }
    return (const char*) languageLevel;
}


/**
 * Normal garbage collection live marking
 *
 * @param liveMark The current live mark.
 */
void Interpreter::live(size_t liveMark)
{
    memory_mark(interpreterInstances);
    memory_mark(localServer);
    memory_mark(versionNumber);
}


/**
 * Flatten the table contents as part of a saved program.
 *
 * @param envelope The envelope we're flattening into.
 */
void Interpreter::liveGeneral(MarkReason reason)
{
  if (reason != SAVINGIMAGE)
  {
      memory_mark_general(interpreterInstances);
      memory_mark_general(localServer);
      memory_mark_general(versionNumber);
  }
}


/**
 * Perform new process initialization.
 */
void Interpreter::processStartup()
{
    // the locks get create in order
    createLocks();
    ActivityManager::createLocks();
    // make sure we have a session queue created for this process
}


/**
 * Handle end of process shutdown.
 */
void Interpreter::processShutdown()
{
    ActivityManager::closeLocks();
    closeLocks();
}


/**
 * Perform interpreter startup processing.
 *
 * @param mode   The startup mode.  This indicates whether we're saving the
 *               image or in shutdown mode.
 */
void Interpreter::startInterpreter(InterpreterStartupMode mode, const char *imageTarget)
{
    // The bootstrap is serialized by the startup lock, not by the resource lock:
    // creating the local server below needs the kernel lock, and the kernel lock
    // must never be requested while holding the resource lock.  See bug #2079.
    StartupSection startup;

    // has everything been shutdown?
    if (!isActive())
    {
        SystemInterpreter::startInterpreter();   // perform system specific initialization
        // initialize the memory manager , and restore the
        // memory image
        memoryObject.initialize(mode == RUN_MODE, imageTarget);
        RexxCreateSessionQueue();
        // create our instances list
        {
            ResourceSection lock;
            interpreterInstances = new_queue();
        }
        // if we have a local server created already, don't recurse.
        if (localServer == OREF_NULL)
        {
            // Get an instance.  This also gives the root activity of the instance
            // the kernel lock.
            InstanceBlock instance;
            RexxObject *t = OREF_NULL;   // required for the findClass call

#if defined(ORX_WASM)
            // the image was made on the build host: .endOfLine is the running
            // host's end of line (SysFileSystem::getLineEnd(), .RexxInfo~endOfLine)
            if (mode == RUN_MODE)
            {
                RexxString *lineEnd = new_string(SysFileSystem::getLineEnd());
                RexxString *saved = (RexxString *)TheEnvironment->get(new_string("ENDOFLINE"));
                if (saved == OREF_NULL || !saved->strCompare(lineEnd))
                {
                    TheEnvironment->put(lineEnd, new_string("ENDOFLINE"));
                }
            }
#endif

            // get the server class from the REXX package where it is a non-public class
            RexxClass *server_class = TheRexxPackage->findClass(new_string("LOCALSERVER"), t);

            // NOTE:  This is a second block so that the
            // protected object's destructor gets run before
            // the activity is removed as the current activity.
            {
                ProtectedObject result;
                // create a new server object
                server_class->messageSend(GlobalNames::NEW, OREF_NULL, 0, result);
                localServer = (RexxObject *)result;
            }
        }
    }
    // we're live now
    active.store(true, std::memory_order_release);
}


/**
 * Initialize an instance .local object.
 */
void Interpreter::initLocal()
{
    // only do this if the local server has already been created.
    if (localServer != OREF_NULL)
    {
        // this will insert the initial .local objects
        ProtectedObject result;
        localServer->messageSend(new_string("INITINSTANCE"), OREF_NULL, 0, result);
    }
}


/**
 * Test whether the current thread is the one that is unloading the libraries.
 */
bool Interpreter::isUnloadingThread()
{
    SysActivity current;
    current.useCurrentThread();
    return current.equals(unloadingThread);
}


/**
 * Wait until no other thread is unloading the libraries, and count this thread
 * as creating an instance.  The unloaders are native code and run without the
 * kernel lock, and then the libraries are removed from storage: a program that
 * ran meanwhile would use a library that is not ready, or not there any more.
 *
 * An unloader can create an instance itself, on its own thread.
 */
Interpreter::CreationBlock::CreationBlock()
{
    for (;;)
    {
        {
            ResourceSection lock;
            if (!unloadingLibraries || isUnloadingThread())
            {
                startingInstances++;
                return;
            }
        }
        unloadedSemaphore().wait();
    }
}


/**
 * The instance is in the list now, or could not be created.
 */
Interpreter::CreationBlock::~CreationBlock()
{
    ResourceSection lock;
    startingInstances--;
}


/**
 * Mark the libraries as being unloaded by this thread, if they can be unloaded.
 * The caller holds the resource lock.
 *
 * @return false if there is an instance, or a thread is creating one, or
 *         the libraries are already being unloaded.
 */
bool Interpreter::UnloadBlock::start()
{
    if (interpreterInstances->items() != 0 || startingInstances != 0 || unloadingLibraries)
    {
        return false;
    }
    unloadingThread = SysActivity::queryThreadID();
    unloadedSemaphore().reset();
    unloadingLibraries = true;
    unloading = true;
    return true;
}


/**
 * Let the other threads create instances again.
 */
Interpreter::UnloadBlock::~UnloadBlock()
{
    if (unloading)
    {
        ResourceSection lock;
        unloadingLibraries = false;
        unloadedSemaphore().post();
    }
}


/**
 * Terminate the global interpreter environment, shutting down
 * all of the interpreter instances that we can and releasing
 * the object heap memory.
 *
 * @return true if everything was shutdown, false if there are reasons
 *         why this can't be shutdown.
 */
bool Interpreter::terminateInterpreter()
{
    // no other thread can create an instance from the check below until we return
    UnloadBlock unloader;
    {
        ResourceSection lock;   // lock in this section
        // if never even started up, then we've got a quick return
        if (!isActive())
        {
            return true;
        }

        // we can only shutdown interpreter instances from the
        // threads that created them.  If we have active instances,
        // this is a "no can do" situation
        if (!unloader.start())
        {
            return false;
        }

    }

    // the resource lock needs to be released here because unloading packages
    // will require the kernel lock, which can never be requested while holding
    // the resource lock
    try
    {
        // this may seem funny, but we need to create an instance
        // to shut down so that the package manager can unload
        // the libraries (it needs to pass a RexxThreadContext
        // pointer out to package unloaders, if they are defined)
        InstanceBlock instance;
        // run whatever uninits we can before we start releasing the libraries
        memoryObject.lastChanceUninit();

        PackageManager::unload();
    }
    catch (ActivityException)
    {
        // we're shutting down, so ignore any failures while processing this
    }


    {
        ResourceSection lock;   // Now that we've released the kernel lock, we need to reacquire the resource lock

        // perform system-specific cleanup
        SystemInterpreter::terminateInterpreter();

        // most interpreter resources will be cleanup automatically, but
        // we need to poke the rxapi daemon and tell it to clean up our session
        // resources.
        RexxDeleteSessionQueue();
    }
    return true;
}


/**
 * Quick test if we're down to just a single interpreter instance.
 *
 * @return true if we're down to a single interpreter instance.
 */
bool Interpreter::lastInstance()
{
    return interpreterInstances->items() == 1;
}


/**
 * Create a new instance and return the instance context pointers
 * and thread context pointer for the instance.
 *
 * @param instance The returned instance pointer.
 * @param threadContext
 *                 The returned thread context pointer.
 * @param options  Options to apply to this interpreter instance.
 *
 * @return 0 if the instance was created ok.
 */
int Interpreter::createInstance(RexxInstance *&instance, RexxThreadContext *&threadContext, RexxOption *options)
{
    try
    {
        // create the instance
        InterpreterInstance *newInstance = createInterpreterInstance(options);
        instance = newInstance->getInstanceContext();
        threadContext = newInstance->getRootThreadContext();
        // we need to ensure we release the kernel lock before returning
        Activity *activity = newInstance->getRootActivity();
        activity->releaseAccess();
        // the activity needs to be in a deactivated state when we return.
        activity->deactivate();
        return 0;
    } catch (ActivityException)
    {
        // not everything works until an instance is actually created, so
        // it's possible we'll see a true failure here, so give back an
        // error condition.
        return RXAPI_MEMFAIL;
    }
}


/**
 * Create a new interpreter instance.  An interpreter instance
 * is an accessible set of threads that constitutes an interpreter
 * environment for the purposes API access.
 *
 * @param exits  The set of exits to use for this invocation.
 * @param defaultEnvironment
 *               The default addressible environment.
 *
 * @return The new interpreter instance.
 */
InterpreterInstance *Interpreter::createInterpreterInstance(RexxOption *options)
{
    // We need to ensure that the interpreter is initialized before we create an
    // interpreter instance.  There are some nasty recursion problems that can result,
    // so this needs to be done carefully and the initialization needs to be protected by
    // the startup lock during the entire process.  Once the interpreter is active this
    // is skipped without taking the lock, so the startup lock is never requested by a
    // thread that holds the kernel lock (bug #2079).
    if (!isActive())
    {
        StartupSection startup;
        // if our instances list has not been created yet, then the memory subsystem has not
        // been created yet.  Keep the lock during the entire process.  (During the bootstrap
        // the list already exists, and this thread already holds the startup lock.)
        if (interpreterInstances == OREF_NULL)
        {
            startInterpreter(RUN_MODE, NULL);
        }
    }

    // the libraries may be being unloaded by another thread: wait for it, and
    // do not let them be unloaded until our instance is in the list
    CreationBlock creation;

    // get a new root activity for this instance.  This might result in pushing a prior level down the
    // stack
    Activity *rootActivity = ActivityManager::getRootActivity();
    // ok, we have an active activity here, so now we can allocate a new instance and bootstrap everything.
    Protected<InterpreterInstance> instance = new InterpreterInstance();

    {
        ResourceSection lock;

        // add this to the active list
        interpreterInstances->append(instance);
    }

    // now that this is protected from garbage collection, go and initialize everything
    instance->initialize(rootActivity, options);
    return instance;
}


/**
 * Shutdown an interpreter instance and remove it from the list
 * of accessible items.
 *
 * @param instance The instance we're shutting down.
 *
 * @return true if this instance was in a state that could be terminated.
 */
bool Interpreter::terminateInterpreterInstance(InterpreterInstance *instance)
{
    // instance has already shut itself down....we need to remove it from
    // the active list.
    ResourceSection lock;

    interpreterInstances->removeItem(instance);
    return true;
}


/**
 * Verify that an instance pointer is if fact a valid, active instance.
 *
 * @param instance The instance to check
 *
 * @return true if this is in our list, false otherwise.
 */
bool Interpreter::isInstanceActive(InterpreterInstance *instance)
{
    ResourceSection lock;

    return interpreterInstances->hasItem(instance);
}


/**
 * Tell the interpreter to have all of the instances halt its activities.
 */
bool Interpreter::haltAllActivities(RexxString *name)
{
    ResourceSection lock;
    bool result = true;

    for (size_t listIndex = 1; listIndex <= interpreterInstances->items(); listIndex++)
    {
        InterpreterInstance *instance = (InterpreterInstance *)interpreterInstances->get(listIndex);
        // halt every thing: every instance, even after one that could not
        // take it (result && ... would skip the rest)
        if (!instance->haltAllActivities(name))
        {
            result = false;
        }
    }
    return result;
}


/**
 * Manage a context where a new interpreter instance is created
 * for the purposes of acquiring an activity, and the activity
 * is released and the instance is terminated upon leaving the
 * block.
 */
InstanceBlock::InstanceBlock()
{
    // Get an instance.  This also gives the root activity of the instance
    // the kernel lock.
    instance = Interpreter::createInterpreterInstance();
    activity = instance->getRootActivity();
}


/**
 * Manage a context where a new interpreter instance is created
 * for the purposes of acquiring an activity, and the activity
 * is released and the instance is terminated upon leaving the
 * block.
 */
InstanceBlock::InstanceBlock(RexxOption *options)
{
    // Get an instance.  This also gives the root activity of the instance
    // the kernel lock.
    instance = Interpreter::createInterpreterInstance(options);
    activity = instance->getRootActivity();
}


/**
 * Manage a context where a new interpreter instance is created
 * for the purposes of acquiring an activity, and the activity
 * is released and the instance is terminated upon leaving the
 * block.
 */
InstanceBlock::InstanceBlock(PRXSYSEXIT exits, const char *env)
{
    size_t optionCount = 0;

    RexxOption options[3];

    // if we have exits specified, add this to the option set
    if (exits != NULL)
    {
        options[optionCount].optionName = REGISTERED_EXITS;
        options[optionCount].option = (void *)exits;
        optionCount++;
    }

    if (env != NULL)
    {
        options[optionCount].optionName = INITIAL_ADDRESS_ENVIRONMENT;
        options[optionCount].option = (CSTRING)env;
        optionCount++;
    }

    // set the marker for the end of the options
    options[optionCount].optionName = NULL;

    // Get an instance.  This also gives the root activity of the instance
    // the kernel lock.
    instance = Interpreter::createInterpreterInstance(&options[0]);
    activity = instance->getRootActivity();
}


/**
 * Release the kernal access and cleanup when the context block
 * goes out of scope.
 */
InstanceBlock::~InstanceBlock()
{
    activity->exitCurrentThread();
    // terminate the instance
    instance->terminate();
}


/**
 * Decode a condition directory into a easier to use
 * structure form for a native code user.  This breaks
 * the directory into its component pieces, including
 * converting values into primitive form using just a single
 * API call.
 *
 * @param conditionObj
 *               A directory object containing the condition information.
 * @param pRexxCondData
 *               The condition data structure that is populated with the
 *               condition information.
 */
void Interpreter::decodeConditionData(DirectoryClass *conditionObj, RexxCondition *condData)
{
    memset(condData, 0, sizeof(RexxCondition));
    conditionObj->checkInitialized();
    RexxString *conditionName = (RexxString *)conditionObj->get(GlobalNames::CONDITION);
    condData->conditionName = (RexxStringObject)conditionName;

    RexxObject *code = (RexxObject *)conditionObj->get(GlobalNames::CODE);
    RexxObject *rc = (RexxObject *)conditionObj->get(GlobalNames::RC);
    // only a SYNTAX condition has an error code, and its RC is the error number
    if (conditionName != OREF_NULL && conditionName->strCompare(GlobalNames::SYNTAX))
    {
        if (code != OREF_NULL)
        {
            condData->code = messageNumber((RexxString *)code);
        }
        if (rc != OREF_NULL)
        {
            // just return the major part
            condData->rc = messageNumber((RexxString *)rc)/1000;
        }
    }
    // ERROR and FAILURE have the return code of a command, which can be any
    // value; anything that is not a whole number leaves rc as 0
    else if (rc != OREF_NULL)
    {
        wholenumber_t number;
        if (rc->numberValue(number))
        {
            condData->rc = number;
        }
    }

    RexxObject *temp = (RexxObject *)conditionObj->get(GlobalNames::MESSAGE);
    if (temp != OREF_NULL)
    {
        condData->message = (RexxStringObject)temp;
    }

    temp = (RexxObject *)conditionObj->get(GlobalNames::ERRORTEXT);
    if (temp != OREF_NULL)
    {
        condData->errortext = (RexxStringObject)temp;
    }

    // RAISE allows any object as the DESCRIPTION, and as the ADDITIONAL
    // information of a condition other than SYNTAX: give them only when they
    // are of the type the structure declares (the condition object has them
    // as they are)
    temp = (RexxObject *)conditionObj->get(GlobalNames::DESCRIPTION);
    if (temp != OREF_NULL && isString(temp))
    {
        condData->description = (RexxStringObject)temp;
    }

    // this could be raised by a termination exit, so there might not be
    // position information available
    temp = (RexxObject *)conditionObj->get(GlobalNames::POSITION);
    if (temp != OREF_NULL)
    {
        condData->position = ((RexxInteger *)temp)->wholeNumber();
    }
    else
    {
        condData->position = 0;
    }

    temp = (RexxObject *)conditionObj->get(GlobalNames::PROGRAM);
    if (temp != OREF_NULL)
    {
        condData->program = (RexxStringObject)temp;
    }

    temp = (RexxObject *)conditionObj->get(GlobalNames::ADDITIONAL);
    if (temp != OREF_NULL && isArray(temp))
    {
        condData->additional = (RexxArrayObject)temp;
    }
}


/**
 * Default class resolution processing done without benefit of
 * a program context.
 *
 * @param className The class name.
 *
 * @return A resolved class object (if any).
 */
RexxClass *Interpreter::findClass(RexxString *className)
{
    RexxString *internalName = className->upper();

    // we search first in the REXX package to ensure that we are
    // getting the real system classes rather than overrides somebody
    // has poked into the environment

    RexxClass *classObject;

    if (TheRexxPackage != OREF_NULL)
    {
        RexxObject *t = OREF_NULL;   // required for the findClass call

        classObject = TheRexxPackage->findClass(internalName, t);
        if (classObject != OREF_NULL)
        {
            return classObject;
        }
    }

    // if not in the system package, check .local, then .environment
    classObject = (RexxClass *)(ActivityManager::getLocalEnvironment(internalName));
    if (classObject != OREF_NULL)
    {
        return classObject;
    }

    return (RexxClass *)(TheEnvironment->get(internalName));
}


/**
 * Return the current queue name.
 *
 * @return The name of the current queue.
 */
RexxString *Interpreter::getCurrentQueue()
{
    RexxObject *queue = ActivityManager::getLocalEnvironment(GlobalNames::STDQUE);

    if (queue == OREF_NULL)              // no queue set?  Default to session
    {
        return GlobalNames::SESSION;     // the session queue is the default
    }
    ProtectedObject result;
    // get the current name from the queue object.
    return(RexxString *)queue->sendMessage(GlobalNames::GET, result);
}


/**
 * Raise a fatal logic error
 *
 * @param desc   The error description.
 */
void Interpreter::logicError (const char *desc)
{
    printf("Logic error: %s\n",desc);
    // the process ends right below: make sure the message is not left in a buffer
    fflush(stdout);

    // allow debugging
#ifdef WIN32
    __debugbreak();
#endif
#ifdef __GNUC__
    __builtin_trap();
#endif
    exit(RC_LOGIC_ERROR);
}


/**
 * Parse out the error code string into the messagecode value
 *
 * @param errorcode The string version of the error code.
 * @param isThrow   true if the code was given to THROW (or to the Throw()
 *                  API), so that an error names THROW instead of RAISE.
 *
 * @return The composite error code number.
 */
wholenumber_t Interpreter::messageNumber(RexxString *errorcode, bool isThrow)
{
    wholenumber_t  primary = 0;          /* Primary part of error code, major */
    wholenumber_t  secondary = 0;        /* Secondary protion (minor code)    */
    wholenumber_t  count;

    // make sure this is a string
    errorcode = (RexxString *)errorcode->stringValue();
    // scan to decimal Point or end of error code.
    const char *decimalPoint;
    for (decimalPoint = errorcode->getStringData(), count = 0; *decimalPoint && *decimalPoint != '.'; decimalPoint++, count++);

    // must be a whole number in the correct range
    if (!new_string(errorcode->getStringData(), count)->numberValue(primary) || primary < 1 || primary >= 100)
    {
        reportException(isThrow ? Error_Expression_result_throw : Error_Expression_result_raise);

    }

    // now shift over the decimal position.
    primary *= 1000;

    // was there a decimal point in this?
    if (*decimalPoint)
    {
        if (!new_string(decimalPoint + 1, errorcode->getLength() - count -1)->numberValue(secondary) || secondary < 0  || secondary >= 1000)
        {
            reportException(isThrow ? Error_Expression_result_throw : Error_Expression_result_raise);
        }
    }
    return primary + secondary;          // add two portions together, return
}


/**
 * Convert the RC of a SYNTAX condition given to RAISE or THROW (or to
 * the Throw() API) to an error number, and check that the error exists.
 *
 * @param rc      The RC value.
 * @param isThrow true for THROW and Throw(), so that the errors name THROW.
 *
 * @return The composite error code number.
 */
wholenumber_t Interpreter::syntaxErrorNumber(RexxObject *rc, bool isThrow)
{
    // the string value of the RC (requestString() always gives a string)
    RexxString *errorcode = rc->requestString();

    wholenumber_t number = messageNumber(errorcode, isThrow);
    wholenumber_t primary = (number / 1000) * 1000;
    // both the primary and the secondary message must exist
    if (getMessageText(primary) == OREF_NULL || (number != primary && getMessageText(number) == OREF_NULL))
    {
        // shown in the "nn.nnn" form of a CODE (93.9), not as 93009
        char work[32];
        snprintf(work, sizeof(work), "%d.%d", (int)(number / 1000), (int)(number % 1000));
        reportException(isThrow ? Error_Execution_error_condition_throw : Error_Execution_error_condition, new_string(work));
    }
    return number;
}


/**
 * Qualify a stream name for this system.
 *
 * @param name   The string stream name
 *
 * @return A string object containing the fully qualified stream name.
 */
RexxString* Interpreter::qualifyFileSystemName(RexxString *name)
{
    QualifiedName qualifiedName(name->getStringData());

    return new_string(qualifiedName);
}

// this causes the error table to be created
#define ERROR_TABLE

// define macros to build entries in the msgEntry table for msg lookup
#define MESSAGE(code, message)   {code, message},

// a define for the message table entries
typedef struct msgEntry
{
     int    code;                          // symbolic code for the message
     const char *message;                  // the error message text
} ERROR_MESSAGE;

#include "RexxErrorMessages.h"

// define macros to bulid entries in the msgMap table for msg lookup */
#define MAJOR(code)   {code, code##_msg},  // Major error codes
#define MINOR(code)   {code, code##_msg},  // Minor error codes (sub-codes)

// definition for error table mappings
typedef struct msgMap
{
     int    code;                          // Symbolic code
     int    msgid;                         // The error message number
} ERROR_MAP;

#include "RexxMessageNumbers.h"        // include  definition of errorcodes
#include "RexxMessageTable.h"          // include actual table definition


/**
 * Retrieve an error message by symbolic error number mapping.
 *
 * @param code   The fully qualified message code.
 *
 * @return The character string message or NULL if not found.
 */
const char* REXXENTRY RexxGetErrorMessage(int code)
{
    for (ERROR_MESSAGE *p = Message_table;
         p->code != 0;
         p++)
    {
        // did we find the target code
        if (p->code == code)
        {
            // make this into a string object
            return p->message;
        }
    }
    // no message retrieved
    return NULL;
}


/**
 * Retrieve an error message by assigned external message number. This is mapped to the appropriate Rexx error code.
 *
 * @param msgid   The message number
 *
 * @return The character string message or NULL if the message is not found.
 */
const char* REXXENTRY RexxGetErrorMessageByNumber(int msgid)
{
    for (ERROR_MAP *p = Message_map_table;
         p->msgid != 0;
         p++)
    {
        // did we find the target code
        if (p->msgid == msgid)
        {
            // make this into a string object
            return RexxGetErrorMessage(p->code);
        }
    }
    // no message retrieved
    return NULL;
}


/**
 * Retrieve the message text for a give error code.
 *
 * @param code   The Rexx error code
 *
 * @return The error message associated with that code.
 */
RexxString* Interpreter::getMessageText(wholenumber_t code)
{
    const char *message = RexxGetErrorMessage((int)code);
    if (message != NULL)
    {
        return new_string(message);
    }
    // no message retrieved
    return OREF_NULL;
}
