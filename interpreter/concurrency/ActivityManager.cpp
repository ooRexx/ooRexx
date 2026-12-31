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

#include "RexxCore.h"
#include "Activity.hpp"
#include "RexxActivation.hpp"
#include "DirectoryClass.hpp"
#include "ActivityManager.hpp"
#include "Interpreter.hpp"
#include "ProtectedObject.hpp"
#include "InterpreterInstance.hpp"
#include "NativeActivation.hpp"
#include "SysActivity.hpp"
#include "QueueClass.hpp"
#include "GlobalProtectedObject.hpp"
#include <chrono>
#include <algorithm>

// The currently active activity.
std::atomic<Activity *> ActivityManager::currentActivity(OREF_NULL);

// available activities we can reuse
QueueClass *ActivityManager::availableActivities = OREF_NULL;

/**
 * The table of all activities. Deliberately allocated and never destroyed: see
 * the declaration for why a static destructor would be a hazard here.
 */
ActivityList &ActivityManager::allActivities()
{
    static ActivityList *theList = new ActivityList();
    return *theList;
}

thread_local int64_t KernelLock::threadUsed = 0;

/**
 * Create the kernel lock.
 */
void KernelLock::create()
{
    guard.create(true);
    created = true;
}


/**
 * Close the kernel lock. From now on, requests do nothing.
 */
void KernelLock::close()
{
    created = false;
    guard.close();
}


/**
 * The time, from a clock that never goes back.
 *
 * @return The time in microseconds.
 */
int64_t KernelLock::now()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}


/**
 * Get in line.
 *
 * @param used   The time that this thread has used the lock.
 * @param time   The time now.
 *
 * @return The waiter for this thread.
 */
KernelLock::Waiter *KernelLock::enqueue(int64_t used, int64_t time)
{
    Waiter *w = pool;
    if (w != NULL)
    {
        pool = w->next;
    }
    else
    {
        w = new Waiter;
        w->sem.create();
    }
    w->granted = false;
    w->awake = false;
    w->away = false;
    w->used = used;
    w->since = time;
    w->next = NULL;
    line.push_back(w);
    lineChanged();
    return w;
}


/**
 * Update what the holder of the lock looks at, after a change in the line.
 */
void KernelLock::lineChanged()
{
    size_t count = 0;
    int64_t least = 0;
    for (Waiter *w : line)
    {
        if (!w->away)
        {
            least = count == 0 ? w->used : std::min(least, w->used);
            count++;
        }
    }
    leastUsed.store(least, std::memory_order_relaxed);
    waiting.store(count, std::memory_order_relaxed);
}


/**
 * Choose who gets the lock next: the one that has used it least and, among
 * those that have used it about the same, the one that came first; but
 * somebody who has waited too long goes before.
 *
 * @param time    The time now.
 * @param overdue Set to true if the one chosen has waited too long.
 *
 * @return The waiter, still in line, or NULL if there is none.
 */
KernelLock::Waiter *KernelLock::choose(int64_t time, bool &overdue)
{
    int64_t tooLong = 2 * (int64_t)(waiting + 1) * TimeSlice;
    // Half a turn is about the same: after each round, all those that take turns have
    // used the lock for the same time but for some microseconds, and those
    // must not change the order.
    int64_t enough = leastUsed + TimeSlice / 2;
    bool first = true;
    overdue = false;
    for (Waiter *w : line)
    {
        if (w->away)
        {
            continue;
        }
        // the first one that we see is the one that has waited longest
        if (first && time - w->since >= tooLong)
        {
            overdue = true;
            return w;
        }
        first = false;
        if (w->used <= enough)
        {
            return w;
        }
    }
    return NULL;
}


/**
 * Take a waiter out of the line, and start its turn.
 *
 * @param w       The waiter.
 * @param time    The time now.
 * @param overdue True if it has waited too long: nobody can interrupt its turn.
 */
void KernelLock::startTurn(Waiter *w, int64_t time, bool overdue)
{
    line.erase(std::find(line.begin(), line.end(), w));
    lineChanged();
    held = true;
    owned = false;
    turnStart = time;
    protectedTurn = overdue;
    heldSince = time;
    holderUsed = w->used + SwitchCost;
    level = std::max(level, w->used);
}


/**
 * Give the lock to the next one in line. There must be one.
 *
 * @param time   The time now.
 *
 * @return The waiter. The caller must post its semaphore.
 */
KernelLock::Waiter *KernelLock::grant(int64_t time)
{
    bool overdue;
    Waiter *w = choose(time, overdue);
    startTurn(w, time, overdue);
    w->granted = true;
    return w;
}


/**
 * Charge the holder with the time since it got the lock.
 *
 * @param time   The time now.
 */
void KernelLock::charge(int64_t time)
{
    holderUsed += time - heldSince;
    heldSince = time;
    // somebody who has been alone for a long time does not owe it to those who come later
    level = std::max(level, holderUsed - TimeSlice);
}


/**
 * The current thread is the owner of the lock.
 */
void KernelLock::own()
{
    held = true;
    owned = true;
    owner = SysActivity::queryThreadID();
    depth = 1;
}


/**
 * Wait in line until we have the lock. The guard is held by the caller,
 * and still is on return.
 *
 * @param w      The waiter, already in line. It is returned to the pool.
 */
void KernelLock::wait(Waiter *w)
{
    // A thread with windows must process its messages while it waits, and a
    // message can call into Rexx on this same thread, and request the lock again.
    // This waiter could not take the lock until that call ends, so
    // meanwhile it is away: it keeps its place, but the lock is not given to it.
    bool messages = SysSemaphore::processesMessages();

    while (!w->granted && held)
    {
        // whoever releases the lock must wake us up
        w->awake = false;
        w->sem.reset();

        if (messages)
        {
            w->away = true;
            lineChanged();
            guard.release();
            messages = SysSemaphore::processMessage();
            guard.request();
            w->away = false;
            lineChanged();
            // look at the lock again before the next message or the wait
            continue;
        }

        guard.release();
        messages = !w->sem.waitOrMessage();
        guard.request();
    }

    // free: take it
    if (!w->granted)
    {
        startTurn(w, now(), false);
    }
    own();
    w->next = pool;
    pool = w;
}


/**
 * Request the lock, and wait until we have it.
 *
 * @param newActivity
 *               true if this is an activity that begins now: it waits for its
 *               turn like those that have been using the lock.
 */
void KernelLock::request(bool newActivity)
{
    // like any other lock, this does nothing if it has not been created
    // yet, or if it has been closed already
    if (!created || !guard.request())
    {
        return;
    }

    if (held && owned && owner == SysActivity::queryThreadID())
    {
        depth++;
        guard.release();
        return;
    }

    int64_t time = now();
    if (held)
    {
        level = std::max(level, holderUsed + (time - heldSince) - TimeSlice);
    }
    int64_t used = std::max(threadUsed, newActivity ? level : level - TimeSlice);

    // the lock is free, and there is nobody else, or the first one in line has not
    // taken it yet and there is something left of the turn
    if (!held && (!hasWaiters() || (time - turnStart < TimeSlice && used - leastUsed < TimeSlice)))
    {
        if (!hasWaiters())
        {
            turnStart = time;
            protectedTurn = false;
        }
        heldSince = time;
        holderUsed = used;
        own();
    }
    else
    {
        Waiter *w = enqueue(used, time);
        // the first one in line is on its way, but the lock is not for whoever comes first
        if (!held)
        {
            grant(time)->sem.post();
        }
        wait(w);
    }
    guard.release();
}


/**
 * Release the lock.
 */
void KernelLock::release()
{
    if (!created || !guard.request())
    {
        return;
    }

    Waiter *w = NULL;
    // only the owner can release it, and only the last time counts
    if (held && owned && owner == SysActivity::queryThreadID() && --depth == 0)
    {
        int64_t time = now();
        charge(time);
        threadUsed = holderUsed;
        held = false;
        owned = false;
        if (hasWaiters())
        {
            if (isOver(time))
            {
                w = grant(time);
            }
            // the lock is free: wake up the first one in line, unless it is awake
            else
            {
                bool overdue;
                w = choose(time, overdue);
                if (w->awake)
                {
                    w = NULL;
                }
                else
                {
                    w->awake = true;
                }
            }
        }
    }
    guard.release();

    if (w != NULL)
    {
        w->sem.post();
    }
}


/**
 * Give the lock to the next one in line, and get in line again. Called only by
 * the owner of the lock.
 */
void KernelLock::yield()
{
    if (!created || !guard.request())
    {
        return;
    }

    if (hasWaiters())
    {
        int64_t time = now();
        charge(time);
        int64_t used = holderUsed;
        Waiter *w = grant(time);
        Waiter *self = enqueue(used, time);
        guard.release();
        w->sem.post();
        guard.request();
        wait(self);
    }
    guard.release();
}


/**
 * The global kernel lock.  Function-local static: a namespace-scope object
 * could be constructed after the ELF constructor that creates the lock (see
 * bug #2078).  Never destroyed, as other threads can still be waiting for it
 * when the process ends.
 */
KernelLock &ActivityManager::kernelLock()
{
    static KernelLock *theLock = new KernelLock();
    return *theLock;
}


/**
 * The process termination semaphore.  Function-local static, as above.
 */
SysSemaphore &ActivityManager::terminationLock()
{
    static SysSemaphore theSem;
    return theSem;
}

// process shutting down flag
bool ActivityManager::processTerminating = false;

// number of active interpreter instances in this process
size_t ActivityManager::interpreterInstances = 0;


/**
 * Initialize the activity manager when the interpreter starts up.
 */
void ActivityManager::init()
{
    availableActivities = new_queue();
    // Defensive only. init() runs once per process, from memoryObject.initialize()
    // via startInterpreter(), whose body is guarded by !isActive(), and active is
    // never cleared -- so no activity exists yet and this list is always already
    // empty. It must NOT be re-entered with a populated list: clearing one would
    // unroot live activities, which is as fatal as keeping stale pointers.
    {
        ResourceSection lock;
        allActivities().clear();
    }
    currentActivity = OREF_NULL;
}


/**
 * Live marking of the objects owned by the activity manager.
 *
 * @param liveMark The current live mark value.
 */
void ActivityManager::live(size_t liveMark)
{
    memory_mark(availableActivities);
    // the list is not a Rexx object, but its contents are, and this is what keeps
    // the activities alive. We already hold kernel access here, so taking the
    // resource lock the maintaining paths hold is the permitted order.
    {
        ResourceSection lock;
        std::vector<Activity *> &acts = allActivities().contents();
        for (size_t i = 0; i < acts.size(); i++)
        {
            RexxInternalObject *entry = acts[i];
            memory_mark(entry);
        }
    }
}

/**
 * Generalized marking of activity manager owned objects.
 *
 * @param reason The marking reason.
 */
void ActivityManager::liveGeneral(MarkReason reason)
{
    // none of these get included in the saved image.  The activity
    // manager shouldn't even be getting marked durin the save, but
    // we make sure for safety.
    if (reason != SAVINGIMAGE)
    {
        memory_mark_general(availableActivities);
        {
            ResourceSection lock;
            std::vector<Activity *> &acts = allActivities().contents();
            for (size_t i = 0; i < acts.size(); i++)
            {
                // markGeneral can update the reference, so write it back
                RexxInternalObject *entry = acts[i];
                memory_mark_general(entry);
                acts[i] = (Activity *)entry;
            }
        }
    }
}


/**
 * Terminate an interpreter instance.  This starts process
 * shutdown if the last instance goes away.
 */
void ActivityManager::createInterpreter()
{
    interpreterInstances++;
}

/**
 * Terminate an interpreter instance.  This starts process
 * shutdown if the last instance goes away.
 */
void ActivityManager::terminateInterpreter()
{
    ResourceSection lock;

    // if this is the last interpreter instance, then shutdown
    // the entire environment.
    interpreterInstances--;
    if (interpreterInstances == 0)
    {
        shutdown();
    }
}


/**
 * Shutdown the activity manager and initiate interpreter termination.
 */
void ActivityManager::shutdown()
{
    processTerminating = true;

    // Go clean up all of the pooled activities.
    clearActivityPool();
}


/**
 * Create a new activation for a toplevel activation using a
 * routine (vs. a method invocation).
 *
 * @param activity The activity we're running on.
 * @param routine  The routine object we're calling.
 * @param code     The code object associated with the method.
 * @param calltype The type of call being made.
 * @param environment
 *                 The initial address environment.
 * @param context  The context of the invocation.
 *
 * @return The newly created activation.
 */
RexxActivation *ActivityManager::newActivation(Activity *activity, RexxActivation *parent, RoutineClass *routine, RexxCode *code, RexxString *calltype, RexxString *environment, ActivationContext context)
{
    // in heavily multithreaded environments, the activation cache is a source for race conditions
    // that can lead to crashes.  Just unconditionally create a new actvation
    return new RexxActivation(activity, parent, routine, code, calltype, environment, context);
}


/**
 * Create a new activation for an internal level call
 * (internal call or interpreted execution).
 *
 * @param activity The activity we're running on.
 * @param parent   The parent activation.  OREF_NULL is used if this is a top-level
 *                 call.
 * @param code     The code object associated with the method.
 * @param context  The context of the invocation.
 *
 * @return The newly created activation.
 */
RexxActivation *ActivityManager::newActivation(Activity *activity, RexxActivation *parent, RexxCode *code, ActivationContext context)
{
    // in heavily multithreaded environments, the activation cache is a source for race conditions
    // that can lead to crashes.  Just unconditionally create a new actvation
    return new RexxActivation(activity, parent, code, context);
}


/**
 * Create a new activation for a method invocation (vs. a
 * program or routine call)
 *
 * @param activity The activity we're running on.
 * @param method   The method object being invoked.
 * @param code     The code object associated with the method.
 *
 * @return The newly created activation.
 */
RexxActivation *ActivityManager::newActivation(Activity *activity, RexxActivation *parent, MethodClass *method, RexxCode *code)
{
    // in heavily multithreaded environments, the activation cache is a source for race conditions
    // that can lead to crashes.  Just unconditionally create a new actvation
    return new RexxActivation(activity, parent, method, code);
}


/**
 * Create a new activation for a a native external call stack
 *
 * @param activity The activity we're running on.
 * @param parent   The parent activation.
 *
 * @return The newly created activation.
 */
NativeActivation *ActivityManager::newNativeActivation(Activity *activity, RexxActivation *parent)
{
    // in heavily multithreaded environments, the activation cache is a source for race conditions
    // that can lead to crashes.  Just unconditionally create a new actvation
    return new NativeActivation(activity, parent);
}


/**
 * Create a new activation for a a native external call stack
 *
 * @param activity The activity we're running on.
 *
 * @return The newly created activation.
 */
NativeActivation *ActivityManager::newNativeActivation(Activity *activity)
{
    // in heavily multithreaded environments, the activation cache is a source for race conditions
    // that can lead to crashes.  Just unconditionally create a new actvation
    return new NativeActivation(activity);
}


/**
 * Obtain a new activity for running on a separate thread.
 *
 * @return The created (or pooled) activity object.
 */
Activity* ActivityManager::createNewActivity()
{
    ResourceSection lock;                // lock the control information
    // we need to protect the new Activity from garbage collection while constructing.
    // unfortunately, we can't use ProtectedObject because that requires an
    // active activity, which we can't guarantee at this point.
    GlobalProtectedObject p;

    // try to get an activity from the cache
    Activity *activity =  (Activity *)availableActivities->pull();
    if (activity == OREF_NULL)
    {
        // we release the resource lock around creating
        // a new activation
        lock.release();
        activity = new Activity(p, true);
        lock.reacquire();
        // add this to our table of all activities
        allActivities().append(activity);
    }
    else
    {
        // We are able to reuse an activity, so just re-initialize it.
        activity->reset();
    }
    return activity;
}


/**
 * Create an activity object for the current thread.
 *
 * @return
 */
Activity *ActivityManager::createCurrentActivity()
{
    // we need to protect the new Activity from garbage collection while constructing.
    // unfortunately, we can't use ProtectedObject because that requires an
    // active activity, which we can't guarantee at this point.
    GlobalProtectedObject p;

    // create an activity object without creating a new thread
    Activity *activity = new Activity(p, false);
    // we need the resource lock while doing this.
    ResourceSection lock;
    // add this to the activity table and return
    allActivities().append(activity);
    return activity;
}


/**
 * Clone off an activity from an existing activity.  Used for
 * message start() are early reply operations.
 *
 * @param parent The currently running activity.  The activity-specific settings are
 *               inherited from the parent.
 *
 * @return A new activity.
 */
Activity *ActivityManager::createNewActivity(Activity *parent)
{
    // create a new activity with the same priority as the parent
    Activity *activity = createNewActivity();
    // copy any needed settings from the parent
    activity->inheritSettings(parent);
    return activity;
}


/**
 * Clear the activty pool of pooled activities.
 */
void ActivityManager::clearActivityPool()
{
    ResourceSection lock;                // critical section, protect interaction with activity queues

    Activity *activity = (Activity *)availableActivities->pull();
    while (activity != OREF_NULL)
    {
        // terminate this thread
        activity->terminatePoolActivity();
        activity = (Activity *)availableActivities->pull();
    }
}


/**
 * Return an activity to the available pool.  If we're in the
 * process of shutting down, or have too many pool activities,
 * we'll return false to tell the activity to completely
 * shut things down.
 *
 * @param activity The activity we're adding back to the available pool.
 *
 * @return true if this was pooled, false if the thread should not wait for
 *         more work.
 */
bool ActivityManager::poolActivity(Activity *activity)
{
    // ResourceSection lock held by caller: bool InterpreterInstance::poolActivity(Activity *activity

    // are we shutting down or have too many threads in the pool?
    if (processTerminating || availableActivities->items() > MAX_THREAD_POOL_SIZE)
    {
        // The thread will end: Activity::runThread() calls activityEnded(),
        // which removes the activity from allActivities() and cleans it up.
        // Do not remove it here: allActivities() is what keeps the activity
        // alive, and runThread() releases the kernel lock and then uses the
        // activity again (in activityEnded()) while holding no lock at all, so a
        // garbage collection on another thread in between would sweep it.
        return false;
    }
    else
    {
        // just add this to the available list
        availableActivities->append(activity);
        return true;   // this was successfully pooled
    }
}


/**
 * Raise a halt condition on an activity.
 *
 * @param thread_id The target thread identifier.
 * @param description
 *                  The description of the halt.
 *
 * @return Returns the halt result.  Returns false if a halt
 *         condition is already pending or the target activity
 *         is not found.
 */
bool ActivityManager::haltActivity(thread_id_t  thread_id, RexxString * description )
{
    ResourceSection lock;
    // locate the activity associated with this thread_id.  If not found, return
    // a failure.
    Activity *activity = findActivity(thread_id);
    if (activity != OREF_NULL)
    {
        return activity->halt(description);
    }
    return false;                        // this was a failure
}


/**
 * Flip on external trace for a thread.
 *
 * @param thread_id The target thread id.
 * @param on_or_off The trace setting.
 *
 * @return true if this worked, false otherwise.
 */
bool ActivityManager::setActivityTrace(thread_id_t thread_id, bool  on_or_off )
{
    ResourceSection lock;
    // locate the activity associated with this thread_id.  If not found, return
    // a failure.
    Activity *activity = findActivity(thread_id);
    if (activity != OREF_NULL)
    {
        return activity->setTrace(on_or_off);
    }
    return false;                        // this was a failure
}


/**
 * Locate the activity associated with a thread
 *
 * @param threadId The target thread id
 *
 * @return The activity, or OREF_NULL if this is not currently in use.
 */
Activity *ActivityManager::findActivity(thread_id_t threadId)
{
    // this is a critical section
    ResourceSection lock;

    // NB:  New activities are pushed on to the end, so it's prudent to search
    // from the list end toward the front of the list.  Also, this ensures we
    // will find the toplevel activity nested on a given thread first.
    for (size_t listIndex = allActivities().lastIndex(); listIndex > 0; listIndex--)
    {
        Activity *activity = (Activity *)allActivities().get(listIndex);
        // this should never happen, but we never return suspended threads
        if (activity->isThread(threadId) && !activity->isSuspended())
        {
            return activity;
        }
    }
    return OREF_NULL;
}


/**
 * Locate the activity associated with the current thread
 *
 * @return The Activity for this thread, if it exists.
 */
Activity *ActivityManager::findActivity()
{
    return findActivity(SysActivity::queryThreadID());
}


/**
 * Really shut down--this exits the process
 *
 * @param retcode The exit return code.
 */
void ActivityManager::exit(int retcode)
{
   ::exit(retcode);
}


/**
 * Release the kernel lock, for the next one in line if there is one.
 */
void ActivityManager::releaseAccess()
{
    currentActivity = OREF_NULL;
    kernelLock().release();
}


/**
 * Let the next one in line have the kernel lock, and get in line again.
 *
 * @param activity The current activity.
 */
void ActivityManager::relinquish(Activity *activity)
{
    if (hasWaiters())
    {
        currentActivity = OREF_NULL;
        activity->setWaitingOnSemaphore(true);
        kernelLock().yield();
        activity->setWaitingOnSemaphore(false);
        activity->setupCurrentActivity();
    }
}


/**
 * Create the global kernel lock for the ActivityManager.
 */
void ActivityManager::createLocks()
{
    kernelLock().create();
    // this needs to be created and set
    terminationLock().create();
    terminationLock().reset();
}


/**
 * Cleanup the global locks for the ActivityManager.
 */
void ActivityManager::closeLocks()
{
    kernelLock().close();
    terminationLock().close();
}


/**
 * Return an activity to the activity pool.
 *
 * @param activityObject
 *               The released activity.
 */
void ActivityManager::returnActivity(Activity *activityObject)
{
    // START OF CRITICAL SECTION
    {
        ResourceSection lock;
        // remove this from the activte list
        allActivities().removeItem(activityObject);
        // if we ended up pushing an old activity down when we attached this
        // thread, then we need to restore the old thread to active state.
        Activity *oldActivity = activityObject->getNestedActivity();

        if (oldActivity != OREF_NULL)
        {
            oldActivity->setSuspended(false);
        }
        // cleanup any system resources this activity might own
        activityObject->cleanupActivityResources();
    }
}


/**
 * Return an activity to the activity pool.
 *
 * @param activityObject
 *               The released activity.
 */
void ActivityManager::activityEnded(Activity *activityObject)
{
    // START OF CRITICAL SECTION
    {
        ResourceSection lock;       // this is a critical section
        // and also remove from the global list
        allActivities().removeItem(activityObject);
        // cleanup any system resources this activity might own
        activityObject->cleanupActivityResources();

        // did we just release the last activity during a shutdown?  The shutdown
        // can now complete.
        if (processTerminating && allActivities().isEmpty())
        {
            // notify any waiters that we're clear
            postTermination();
        }
    }
}


/**
 * Get a root activity for a new interpreter instance.
 *
 * @return The newly created activity.
 */
Activity *ActivityManager::getRootActivity()
{
    // it's possible we already have an activity active for this thread.  That
    // most likely occurs in nested RexxStart() calls.  Get that activity first,
    // and if we have one, we'll need to push this down.
    Activity *oldActivity = findActivity();

    // we need to lock the kernel to have access to the memory manager to
    // create this activity.
    lockKernel();

    // get a new activity object
    Activity *activityObject = createCurrentActivity();

    // mark this as the root activity for an interpreter instance.  Some operations
    // are only permitted from the root threads.
    activityObject->setInterpreterRoot();

    // Do we have a nested interpreter call occurring on the same thread?  We need to
    // mark the old activity as suspended, and chain this to the new activity.
    handleNestedActivity(activityObject, oldActivity);

    activityObject->activate();        // let the activity know it's in use, potentially nested
    activityObject->setupCurrentActivity();     // set this as the current activity
    return activityObject;
}


/**
 * return a root activity when an interpreter instance
 * terminates.
 */
void ActivityManager::returnRootActivity(Activity *activity)
{
    // detach this from the instance.  This will also reactivate
    // and nested activity that's been pushed down.
    activity->detachInstance();
    // make sure we release any system resources used by this activity, such as the semaphores
    activity->cleanupActivityResources();

    ResourceSection lock;                // need the control block locks
    // remove this from the activity list so it will never get
    // picked up again.
    allActivities().removeItem(activity);
}


/**
 * Handle nesting of activities caused by recursive reentry into the
 * interpreter with a new attach or instance.
 *
 * @param newActivity
 *               The newly created activity object.
 * @param oldActivity
 *               The (potential) old activity.
 */
void ActivityManager::handleNestedActivity(Activity *newActivity, Activity *oldActivity)
{
    // Do we have a nested interpreter call occurring on the same thread?  We need to
    // mark the old activity as suspended, and chain this to the new activity.
    if (oldActivity != OREF_NULL)
    {
        // (The old activity might be waiting for the kernel lock, if a window
        // message has been processed during the wait.  The lock is not given to
        // it meanwhile: see KernelLock::wait().)
        oldActivity->setSuspended(true);
        // this pushes this down the stack.
        newActivity->setNestedActivity(oldActivity);
    }
}


/**
 * Attach an activity to an interpreter instance
 *
 * @param instance The interpreter instance involved.
 *
 * @return A new activity instance created for this thread. This
 *         activity will own the kernel lock on return.
 */
Activity *ActivityManager::attachThread()
{
    // it's possible we already have an activity active for this thread.  That
    // most likely occurs in nested RexxStart() calls.
    Activity *oldActivity = findActivity();
    // we have an activity created for this thread already.  The interpreter instance
    // should already have handled the case of an attach for an already attached thread.
    // so we're going to have a new activity to create, and potentially an existing one to
    // suspend.

    // we need to lock the kernel to have access to the memory manager to
    // create this activity. This is an "unowned" lock, since there will not be
    // an activity connected with it.
    lockKernel();

    // now that we have the lock, we can allocate an activity object
    // from the heap.
    Activity *activityObject = createCurrentActivity();
    // Do we have a nested interpreter call occurring on the same thread?  We need to
    // mark the old activity as suspended, and chain this to the new activity.
    handleNestedActivity(activityObject, oldActivity);

    // We own the kernel lock, but there is no current activity set. While still
    // locked, make this the current activity and return. We don't want to release
    // the lock yet because the garbage collector could get triggered on another
    // thread.
    activityObject->setupCurrentActivity();
    return activityObject;
}


/**
 * Get an already existing activity for the current thread and
 * give it kernel access before returning.  This will fail if
 * the thread has not been properly attached.
 *
 * @return The activity for this thread.
 */
Activity *ActivityManager::getActivity()
{
    // it's possible we already have an activity active for this thread.  That
    // most likely occurs in nested RexxStart() calls.
    Activity *activityObject = findActivity();
    // we generally should have something.  Somehow we have an improperly
    // attached thread.  Just return a failure indicator.
    if (activityObject == OREF_NULL)
    {
        return OREF_NULL;
    }
    // go acquire the kernel lock and take care of nesting
    activityObject->enterCurrentThread();
    return activityObject;             // Return the activity for thread
}


/**
 * Retrieve a variable from the current local environment
 * object.
 *
 * @param name   The name of the environment variable.
 *
 * @return The object stored in .local at the requested name.
 */
RexxObject *ActivityManager::getLocalEnvironment(RexxString *name)
{
    if (currentActivity == OREF_NULL)
    {
        return TheNilObject;
    }
    return currentActivity.load()->getLocalEnvironment(name);
}


/**
 * Retrieve the current .local directory instance.
 *
 * @return The .local directory for the current activity.
 */
DirectoryClass *ActivityManager::getLocal()
{
    if (currentActivity == OREF_NULL)
    {
        return OREF_NULL;
    }
    return currentActivity.load()->getLocal();
}


/**
 * Enter a native context block.  This will locate the appropriate
 * activity for this callback and acquire kernel access on that
 * activity.  If this thread has never been used, then a new
 * interpreter instance will be created and the thread attached
 * to that instance.
 */
NativeContextBlock::NativeContextBlock()
{
    // default to no instance
    instance = OREF_NULL;
    activity = ActivityManager::getActivity();
    // if not reentering on an existing thread, we create a new instance
    // temporarily to service this request.  Many functions will
    // not make sense called this way.
    if (activity == OREF_NULL)
    {
        // Get an instance.  This also gives the root activity of the instance
        // the kernel lock.
        instance = Interpreter::createInterpreterInstance();
        activity = instance->getRootActivity();

    }
    self = (NativeActivation *)activity->getTopStackFrame();
}


/**
 * Release the kernal access and cleanup when the context block
 * goes out of scope.
 */
NativeContextBlock::~NativeContextBlock()
{
    activity->exitCurrentThread();
    if (instance != OREF_NULL)
    {
        // terminate the instance
        instance->terminate();
    }
}


/**
 * Protect an object that associated with the current native
 * context.  This creates a local reference that will lock
 * the object into memory until the native activation is
 * popped off the stack.
 *
 * @param o      The object to protect (can be null).
 *
 * @return The protected object.
 */
RexxObject *NativeContextBlock::protect(RexxObject *o)
{
    self->createLocalReference(o);
    return o;
}

