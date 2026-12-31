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

#ifndef RexxInterpreter_Included
#define RexxInterpreter_Included

#include <atomic>
#include "RexxCore.h"
#include "SysSemaphore.hpp"


class InterpreterInstance;
class ListClass;
class Activity;

class Interpreter
{
public:
    typedef enum
    {
        SAVE_IMAGE_MODE = 0,       // image creation
        RUN_MODE = 1               // normal run mode
    } InterpreterStartupMode;

    static void init();

    static void live(size_t);
    static void liveGeneral(MarkReason reason);

    static void processStartup();
    static void processShutdown();

    static inline bool getResourceLock() { return resourceLock().request(); }
    static inline void releaseResourceLock() { resourceLock().release(); }
    static inline bool getStartupLock() { return startupLock().request(); }
    static inline void releaseStartupLock() { startupLock().release(); }
    static inline void createLocks()
    {
        // held for the whole bootstrap, so not a critical-time lock
        startupLock().create();
        // this is a critical-time lock, which involves special processing on Windows
        resourceLock().create(true);
        // posted when no thread is unloading the libraries
        unloadedSemaphore().create();
    }

    static inline void closeLocks()
    {
        unloadedSemaphore().close();
        resourceLock().close();
        startupLock().close();
    }

    static int createInstance(RexxInstance *&instance, RexxThreadContext *&threadContext, RexxOption *options);
    static bool terminateInterpreter();
    static void startInterpreter(InterpreterStartupMode mode, const char *imageTarget);
    static inline bool isTerminated() { return !active.load(std::memory_order_acquire); }
    static inline bool isActive() { return active.load(std::memory_order_acquire); }
    static bool lastInstance();
    static InterpreterInstance *createInterpreterInstance(RexxOption *options);
    static inline InterpreterInstance *createInterpreterInstance() { return createInterpreterInstance(NULL); }
    static bool terminateInterpreterInstance(InterpreterInstance *instance);
    static bool isInstanceActive(InterpreterInstance *instance);
    static RexxString *getVersionString();
    static void initLocal();
    static size_t getInterpreterVersion();      // defined in Version.cpp
    static size_t getLanguageLevel();           // defined in Version.cpp
    static RexxString *getMessageText(wholenumber_t code);

    static inline int getWordSize()
    {
        return sizeof(void *) * 8;
    }

    static inline bool isBigEndian()
    {
        static  const  int mfcone=1;                 // constant 1
        static  const  char *mfctop=(const char *)&mfcone; // -> top byte
        #define LITEND *mfctop             // named flag; 1=little-endian

        return LITEND == 0;
    }


    static void logicError (const char *desc);
    static wholenumber_t messageNumber(RexxString *, bool isThrow = false);
    static wholenumber_t syntaxErrorNumber(RexxObject *, bool isThrow);
    static bool haltAllActivities(RexxString *);
    static void decodeConditionData(DirectoryClass *conditionObj, RexxCondition *condData);
    static RexxClass *findClass(RexxString *className);
    static RexxString *getCurrentQueue();

    static RexxObject *localServer;         // local environment initialization server
    static RexxString* qualifyFileSystemName(RexxString *name);

    static const char *getLanguageLevelString();
    static const char *getBuildDate();

protected:

    // Counts a thread as creating an instance until the end of the block.  If
    // another thread is unloading the libraries, waits first until it has finished.
    // See bug #2303.
    class CreationBlock
    {
    public:
        CreationBlock();
        ~CreationBlock();
    };

    // Marks the libraries as being unloaded by this thread until the end of the
    // block, unless an instance exists or is being created.
    class UnloadBlock
    {
    public:
        UnloadBlock() : unloading(false) { }
        ~UnloadBlock();
        bool start();
    protected:
        bool unloading;
    };

    // IMPORTANT NOTE: To avoid deadlocks, never request the kernel lock while holding the resourceLock,
    // otherwise deadlocks are possible. It is permissible to request the resource lock while holding the
    // kernel lock, but this ordering must be strictly observed.
    // The startup lock comes before both: it serializes the one-time bootstrap in
    // startInterpreter(), which needs the kernel lock to create the local server, so it
    // is taken first (startup lock, then kernel lock, then resource lock) and is never
    // requested while holding the kernel lock or the resource lock.  See bug #2079.
    static SysMutex &startupLock();   // serializes interpreter startup
    // NOTE: this is a function returning a reference to a function-local static, not
    // a namespace-scope object.  See the definition in Interpreter.cpp for why (bug #2078).
    static SysMutex &resourceLock();  // use to lock resources accessed outside of kernel global lock
    static SysSemaphore &unloadedSemaphore();  // instance creation waits on this while the libraries are unloaded
    // the resource lock protects these
    static bool        isUnloadingThread();
    static bool        unloadingLibraries;     // a thread is unloading the libraries...
    static thread_id_t unloadingThread;        // ...and this is the thread
    static size_t      startingInstances;      // the number of threads that are creating an instance
    // NOTE: the lock for the activity dispatch queue is owned by WaitingActivityQueue,
    // which is the only thing that can reach the queue it protects.
    static int    initializations;   // indicates whether we're terminated or not
    static QueueClass *interpreterInstances;  // the set of interpreter instances
    static std::atomic<bool> active; // indicates whether the interpreter is initialized
    static RexxString *versionNumber;  // our version number information

    static char *languageLevel;       // the language level of this interpreter
};


/**
 * Block control for the startup lock.  See bug #2079.
 */
class StartupSection
{
public:
    inline StartupSection()
    {
        // as with ResourceSection, never unlock what was not acquired (bug #2071)
        acquired = Interpreter::getStartupLock();
    }

    inline ~StartupSection()
    {
        if (acquired)
        {
            Interpreter::releaseStartupLock();
        }
    }

private:

    bool acquired;
};


/**
 * Block control for access to the resource lock.
 */
class ResourceSection
{
public:
    inline ResourceSection()
    {
        // if the acquire fails we must NOT unlock in the destructor.  An unbalanced
        // unlock on a recursive mutex decrements the count and can drop a lock an
        // outer scope still believes it holds, destroying mutual exclusion for
        // everyone.  See bug #2071.
        terminated = !Interpreter::getResourceLock();
    }

    inline ~ResourceSection()
    {
        if (!terminated)
        {
            Interpreter::releaseResourceLock();
        }
    }

    inline void release()
    {
        if (!terminated)
        {
            Interpreter::releaseResourceLock();
            terminated = true;
        }
    }


    inline void reacquire()
    {
        if (terminated)
        {
            terminated = !Interpreter::getResourceLock();
        }
    }

private:

    bool terminated;       // we can release these as needed
};


// NOTE: DispatchSection is declared in ActivityManager.hpp, next to the dispatch
// queue it guards.


class InstanceBlock
{
public:
    InstanceBlock();
    InstanceBlock(RexxOption *options);
    InstanceBlock(PRXSYSEXIT exits, const char *env);
    ~InstanceBlock();

    Activity         *activity;    // our current activity
    InterpreterInstance  *instance;    // potential interpreter instance
};


#endif
