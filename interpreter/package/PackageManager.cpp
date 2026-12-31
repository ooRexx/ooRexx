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
/* Primitive Package management                                               */
/*                                                                            */
/******************************************************************************/

#include "RexxCore.h"
#include "PackageManager.hpp"
#include "LibraryPackage.hpp"
#include "Interpreter.hpp"
#include "NativeCode.hpp"
#include "StringTableClass.hpp"
#include "ActivityManager.hpp"
#include "RoutineClass.hpp"
#include "RexxInternalApis.h"
#include "ProtectedObject.hpp"
#include "SecurityManager.hpp"
#include "WeakReferenceClass.hpp"
#include "RexxActivation.hpp"
#include "PackageClass.hpp"
#include "LanguageParser.hpp"
#include "BufferClass.hpp"
#include "StringTableClass.hpp"
#include "MethodArguments.hpp"

// this first set is the inital image set, which we preserve the references
// to in order to reset the package loads when the Rexx environment shuts down
StringTable *PackageManager::imagePackages = OREF_NULL;
StringTable *PackageManager::imagePackageRoutines = OREF_NULL;
StringTable *PackageManager::imageRegisteredRoutines = OREF_NULL;
StringTable *PackageManager::imageLoadedRequires = OREF_NULL;

StringTable *PackageManager::packages = OREF_NULL;        // our loaded packages
StringTable *PackageManager::packageRoutines = OREF_NULL;     // table of functions loaded from packages
StringTable *PackageManager::registeredRoutines = OREF_NULL;
StringTable *PackageManager::loadedRequires = OREF_NULL;

size_t PackageManager::loadingLibraries = 0;

#if defined(ORX_WASM)
extern RexxPackageEntry rxsock_package_entry;
extern RexxPackageEntry rxregexp_package_entry;
extern RexxPackageEntry rxmath_package_entry;
extern RexxPackageEntry rxchecksum_package_entry;
extern RexxPackageEntry hostemu_package_entry;
extern RexxPackageEntry rxwasmsys_package_entry;

// Extension packages linked into the WASM interpreter (there is no dlopen).
// They are registered as internal packages when the image is built, so
// ::REQUIRES of their .cls files and RxFuncAdd() find them without loading
// a shared library.  Sockets only when the build links them (CMakeLists.txt,
// ORX_WASM_SYSTEM_PACKAGES).  rxunixsys is not here on purpose: most of what
// it gives is Unix's alone, so ::REQUIRES of it fails as on Windows.
const PackageManager::EmbeddedPackage PackageManager::embeddedPackages[] =
{
#if defined(ORX_WASM_RXSOCK)
    { "rxsock",   &rxsock_package_entry,   true },
#endif
    { "rxregexp", &rxregexp_package_entry, true },
    { "rxmath",   &rxmath_package_entry,   true },
    { "rxchecksum", &rxchecksum_package_entry, true },
    { "hostemu",  &hostemu_package_entry,  false },
    { "rxwasmsys", &rxwasmsys_package_entry, false },
    { NULL, NULL, false }
};


/**
 * Find the embedded package entry matching a restored internal package.
 *
 * @param package The library package restored from the image.
 *
 * @return The package entry, or NULL if this is not an embedded package.
 */
RexxPackageEntry *PackageManager::findEmbeddedPackage(LibraryPackage *package)
{
    for (const EmbeddedPackage *e = embeddedPackages; e->name != NULL; e++)
    {
        if (package->isPackage(new_string(e->name)))
        {
            return e->entry;
        }
    }
    return NULL;
}
#endif

/**
 * Initialize the package manager global state.
 */
void PackageManager::initialize()
{
    packages = new_string_table();             // create the tables for the manager
    packageRoutines = new_string_table();
    registeredRoutines = new_string_table();
    loadedRequires = new_string_table();
    // load the internal library first
    loadInternalPackage(GlobalNames::REXX, rexxPackage);
    // REXXUTIL is also an internally contained package
    loadInternalPackage(GlobalNames::REXXUTIL, rexxutilPackage);
#if defined(ORX_WASM)
    for (const EmbeddedPackage *e = embeddedPackages; e->name != NULL; e++)
    {
        if (e->inImage)
        {
            loadInternalPackage(new_string(e->name), e->entry);
        }
    }
#endif
}


/**
 * Return the information that needs to be saved in the saved
 * image.
 *
 * @return An array of the items added to the saved image.
 */
ArrayClass *PackageManager::getImageData()
{
    ArrayClass *imageArray = new_array(IMAGE_ARRAY_SIZE);
    imageArray->put(packages, IMAGE_PACKAGES);
    imageArray->put(packageRoutines, IMAGE_PACKAGE_ROUTINES);
    imageArray->put(registeredRoutines, IMAGE_REGISTERED_ROUTINES);
    imageArray->put(loadedRequires, IMAGE_REQUIRES);

    return imageArray;
}


/**
 * Restore the saved image data.
 *
 * @param imageArray The array we placed in the save image originally.
 */
void PackageManager::restore(ArrayClass *imageArray)
{
    // The memory manager is not initialized yet, so we just store the references
    // at this point.  A little later, we'll replace these with copies.
    imagePackages = (StringTable *)imageArray->get(IMAGE_PACKAGES);
    imagePackageRoutines = (StringTable *)imageArray->get(IMAGE_PACKAGE_ROUTINES);
    imageRegisteredRoutines = (StringTable *)imageArray->get(IMAGE_REGISTERED_ROUTINES);
    imageLoadedRequires = (StringTable *)imageArray->get(IMAGE_REQUIRES);
}


/**
 * Restore the saved image data to operational status
 */
void PackageManager::restore()
{
    // we use copies of the image directories to avoid old-to-new image problems.
    // this also allows us to restore the environment after interpreter shutdown
    packages = (StringTable *)imagePackages->copy();
    packageRoutines = (StringTable *)imagePackageRoutines->copy();
    registeredRoutines = (StringTable *)imageRegisteredRoutines->copy();
    loadedRequires = (StringTable *)imageLoadedRequires->copy();

    for (HashContents::TableIterator iterator = packages->iterator(); iterator.isAvailable(); iterator.next())
    {
        // get the next package
        LibraryPackage *package = (LibraryPackage *)iterator.value();
        // not one of the internal packages, so reload.
        if (!package->isInternal())
        {
            package->reload();
            package->makeInternal();   // make this part of the persistent set now
        }
        else
        {
            // we just have two internal packages to worry about
            if (package->isPackage(GlobalNames::REXX))
            {
                // the main REXX package
                package->reload(rexxPackage);
            }
            else
            {
#if defined(ORX_WASM)
                RexxPackageEntry *embedded = findEmbeddedPackage(package);
                package->reload(embedded != NULL ? embedded : rexxutilPackage);
#else
                // the only other choice is the REXXUTIL package
                package->reload(rexxutilPackage);
#endif
            }
        }
    }
}


/**
 * Normal live marking.
 */
void PackageManager::live(size_t liveMark)
{
    // These variables reference objects that reside inside the loaded
    // image, which never gets marked or swept, so it is not necessary
    // for these to be marked:
    // imagePackages
    // imagePackageRoutines
    // imageRegisteredRoutines
    // imageLoadedRequires

    memory_mark(packages);
    memory_mark(packageRoutines);
    memory_mark(registeredRoutines);
    memory_mark(loadedRequires);
}

/**
 * Generalized live marking.
 */
void PackageManager::liveGeneral(MarkReason reason)
{
    memory_mark_general(packages);
    memory_mark_general(packageRoutines);
    memory_mark_general(registeredRoutines);
    memory_mark_general(loadedRequires);
}


/**
 * Mark a library as being loaded.  Its loader runs without the kernel lock, so
 * other activities can run before it ends: they must wait until this block ends,
 * also if it ends with an error.
 *
 * @param p      The library.
 */
PackageManager::LoadingBlock::LoadingBlock(LibraryPackage *p) : package(p)
{
    loadingLibraries++;
    package->startLoading(ActivityManager::currentActivity);
}


/**
 * The library is not being loaded any more.  We have the kernel lock.
 */
PackageManager::LoadingBlock::~LoadingBlock()
{
    loadingLibraries--;
    package->endLoading();
}


/**
 * Resolve a named package, dynamically loading the package
 * if not already in the table.
 *
 * @param name   The name of the library associated with this package.
 *
 * @return A resolved package...throws an exception if the package
 *         is not loadable.
 */
LibraryPackage *PackageManager::getLibrary(RexxString *name)
{
    // have we already loaded this package?
    // may need to bootstrap it up first.
    LibraryPackage *package = loadLibrary(name);
    if (package == NULL)
    {
        // this is an error
        reportException(Error_Execution_library, name);
    }
    return package;
}


/**
 * Attempt to load a library without raising an error.  Returns
 * a LibraryPackage object for the library if the load was successful.
 *
 * @param name   The target library name.
 *
 * @return A LibraryPackage object for the library, or OREF_NULL if was
 *         not resolvable.
 */
LibraryPackage *PackageManager::loadLibrary(RexxString *name)
{
    // have we already loaded this package?
    // may need to bootstrap it up first.
    LibraryPackage *package = (LibraryPackage *)packages->get(name);
    if (package != OREF_NULL && package->isLoading())
    {
        // the other activity may fail to load it, and then it is our turn
        ProtectedObject p(name);
        while (package != OREF_NULL && package->waitForLoading(ActivityManager::currentActivity))
        {
            package = (LibraryPackage *)packages->get(name);
        }
    }
#if defined(ORX_WASM)
    // an embedded package that is loaded on first request?
    if (package == NULL)
    {
        for (const EmbeddedPackage *e = embeddedPackages; e->name != NULL; e++)
        {
            if (!e->inImage && name->strCaselessCompare(e->name))
            {
                loadInternalPackage(name, e->entry);
                return (LibraryPackage *)packages->get(name);
            }
        }
    }
#endif
    if (package == NULL)
    {
        package = new LibraryPackage(name);
        // add this to our package list.
        packages->put(package, name);
        LoadingBlock loading(package);
        // now force the package to load.
        if (!package->load())
        {
             // unable to load the library, so remove this and return NULL.
             packages->remove(name);
             return OREF_NULL;
        }
    }
    return package;
}


/**
 * Create a Native method from a registered package.
 *
 * @param packageName
 *                   The name of the package the library is loaded from.
 *
 * @param methodName The name of the procedure to resolve from the package.
 *
 * @return A Native method that represents this package entry.  Returns
 *         NULL if not found.
 */
NativeMethod *PackageManager::resolveMethod(RexxString *packageName, RexxString *methodName)
{
    // have we already loaded this package?
    // may need to bootstrap it up first.
    LibraryPackage *package = getLibrary(packageName);

    // now see if this can be resolved.
    return package->resolveMethod(methodName);
}


/**
 * Quietly create a Native method from a registered package.
 *
 * @param packageName
 *                   The name of the package the library is loaded from.
 *
 * @param methodName The name of the procedure to resolve from the package.
 *
 * @return A Native method that represents this package entry.  Returns
 *         NULL if not found.
 */
NativeMethod *PackageManager::loadMethod(RexxString *packageName, RexxString *methodName)
{
    // have we already loaded this package?
    // may need to bootstrap it up first.
    LibraryPackage *package = loadLibrary(packageName);
    // silently fail this if it couldn't load
    if (package == OREF_NULL)
    {
        return OREF_NULL;
    }

    // now see if this can be resolved.
    return package->resolveMethod(methodName);
}



/**
 * Resolve a package function activator.
 *
 * @param function  The function name.
 * @param package   The package/library name.
 * @param procedure Procedure name.  Only used if directly loaded from a library
 *                  file.
 *
 * @return A function activator for this function, if it can be
 *         resolved.
 */
RoutineClass *PackageManager::resolveRoutine(RexxString *function, RexxString *packageName, RexxString *procedure)
{
    // see if we have this one already
    RoutineClass *func = (RoutineClass *)registeredRoutines->get(function);

    // if we have this, then we can return it directly.
    if (func != OREF_NULL)
    {
        return func;
    }

    // if the library is an ooRexx package, an entry that it defines as a
    // new-style routine cannot be called as a registered (classic) function:
    // the symbol of that name has another signature, and calling it crashed
    // (bug #2188).
    // RxFuncAdd() never gets here for a package library.
    LibraryPackage *package = loadLibrary(packageName);
    if (package != OREF_NULL)
    {
        RexxRoutineEntry *entry = package->locateRoutineEntry(procedure);
        if (entry != NULL && entry->style != ROUTINE_CLASSIC_STYLE)
        {
            return OREF_NULL;
        }
    }

    const char *functionName = function->getStringData();
    const char *libraryName = packageName->getStringData();
    const char *procedureName = procedure->getStringData();

    RexxReturnCode rc;
    {
        UnsafeBlock releaser;   // don't hold the block while making the API call
        // go register this (it may already be registered, which is fine)
        rc = RexxRegisterFunctionDll(functionName, libraryName, procedureName);
    }

    // resolve a registered entry, if we can and add it to the cache
    func = createRegisteredRoutine(function);
    // if it cannot be resolved, do not leave behind a registration we just
    // made: it is global, and RxFuncQuery() would report the function as
    // available to every later process (bug #2134)
    if (func == OREF_NULL && rc == RXFUNC_OK)
    {
        UnsafeBlock releaser;
        RexxDeregisterFunction(functionName);
    }
    return func;
}


/**
 * Resolve a registered function.
 *
 * @param function  The function name.
 *
 * @return A function activator for this function, if it can be
 *         resolved.
 */
RoutineClass *PackageManager::resolveRoutine(RexxString *function)
{
    // see if we have this one already as a package function
    RoutineClass *func = getLoadedRoutine(function);

    // if we have this, then we can return it directly.
    if (func != OREF_NULL)
    {
        return func;
    }

    // resolve a registered entry, if we can and add it to the cache
    return createRegisteredRoutine(function);
}


/**
 * Resolve a package function.  This goes explicitly to a loaded
 * package to resolve the name rather than relying on the global
 * cache.  This will resolve to the same routine object as the
 * global cache, but this prevents us from picking one a
 * different one in case of a name conflict.
 *
 * @param packageName
 *                 The package name.
 * @param function The function name.
 *
 * @return A routine object for this function.
 */
RoutineClass *PackageManager::resolveRoutine(RexxString *packageName, RexxString *function)
{
    // have we already loaded this package?
    // may need to bootstrap it up first.
    LibraryPackage *package = getLibrary(packageName);

    // now see if this can be resolved.
    return package->resolveRoutine(function);
}


/**
 * Quietly load a package function.  This goes explicitly to a
 * loaded package to resolve the name rather than relying on the
 * global cache.  This will resolve to the same routine object
 * as the global cache, but this prevents us from picking one a
 * different one in case of a name conflict.
 *
 * @param packageName
 *                 The package name.
 * @param function The function name.
 *
 * @return A routine object for this function.
 */
RoutineClass *PackageManager::loadRoutine(RexxString *packageName, RexxString *function)
{
    // have we already loaded this package?
    // may need to bootstrap it up first.
    LibraryPackage *package = loadLibrary(packageName);
    if (package == OREF_NULL)
    {
        return OREF_NULL;
    }

    // now see if this can be resolved.
    return package->resolveRoutine(function);
}



/**
 * Test for one of the retired routines of the REXX package: BEEP, DIRECTORY
 * and FILESPEC, built-in functions since 5.3.0 (see
 * BuiltinFunctionSupport.hpp).  The routines stay in packageRoutines, where
 * callNativeRoutine() finds them for the programs compiled by older
 * releases, which call them as external routines.  But, as for any other
 * built-in function, RxFuncQuery() must not report an external function of
 * that name, and RxFuncAdd() must be able to register one (which a call in
 * source code does not reach, as for any other built-in function).
 *
 * @param name   The uppercase function name.
 *
 * @return true for BEEP, DIRECTORY and FILESPEC.
 */
bool PackageManager::isRetiredRoutine(RexxString *name)
{
    return name->strCompare("BEEP") || name->strCompare("DIRECTORY") || name->strCompare("FILESPEC");
}


/**
 * Locate an already loaded function.
 *
 * @param function  The function name.
 *
 * @return A function activator for this function, if it can be
 *         resolved.
 */
RoutineClass *PackageManager::getLoadedRoutine(RexxString *function)
{
    // see if we have this one already as a package function (the retired
    // routines of the REXX package are not reported: see isRetiredRoutine())
    RoutineClass *func = getPackageRoutine(function);

    // if we have this, then we can return it directly.
    if (func != OREF_NULL && !isRetiredRoutine(function))
    {
        return func;
    }

    // see if we have this one already as a registered function
    return (RoutineClass *)registeredRoutines->get(function);
}


/**
 * Create a new registered function entry and add to the
 * function cache.
 *
 * @param function
 *
 * @return
 */
RoutineClass *PackageManager::createRegisteredRoutine(RexxString *function)
{
    REXXPFN entry = NULL;

    const char *functionName = function->getStringData();

    {
        UnsafeBlock releaser;    // don't hold the lock while calling
        // now go resolve this entry pointer
        RexxResolveRoutine(functionName, &entry);
    }

    // this is a failure
    if (entry == NULL)
    {
        return OREF_NULL;
    }

    // an entry point that an ooRexx package defines as a new-style routine
    // cannot be called as a registered (classic) function: it has another
    // signature, and calling it crashed (bug #2188).  The registration may
    // not be the one a ::ROUTINE directive asks for (rxapi keeps
    // registrations between processes, and a host can make them), so check
    // the entry point that was actually resolved.
    if (isNewStyleRoutineEntry((void *)entry))
    {
        return OREF_NULL;
    }

    // create a code handler and add to the cache
    RoutineClass *func = new RoutineClass(function, new RegisteredRoutine(function, (RexxRoutineHandler *)entry));
    registeredRoutines->put(func, function->upper());
    // we got this
    return func;
}


/**
 * Check whether a package table defines an entry point as a routine that is
 * not classic style.
 *
 * @param package The package table (may be NULL).
 * @param entry   The entry point.
 *
 * @return true if the table has this entry point as a new-style routine.
 */
static bool isNewStyleIn(RexxPackageEntry *package, void *entry)
{
    if (package == NULL || package->routines == NULL)
    {
        return false;
    }
    for (RexxRoutineEntry *routine = package->routines; routine->style != 0; routine++)
    {
        if (routine->entryPoint == entry)
        {
            return routine->style != ROUTINE_CLASSIC_STYLE;
        }
    }
    return false;
}


/**
 * Check whether an entry point is a new-style (not classic) routine of an
 * ooRexx package: one of the packages already loaded (the internal ones
 * included), or the package of the library that contains it.
 *
 * @param entry  The entry point.
 *
 * @return true if a package defines this entry point as a routine that is not
 *         classic style.
 */
bool PackageManager::isNewStyleRoutineEntry(void *entry)
{
    for (HashContents::TableIterator iterator = packages->iterator(); iterator.isAvailable(); iterator.next())
    {
        LibraryPackage *package = (LibraryPackage *)iterator.value();
        if (isNewStyleIn(package->getPackageEntry(), entry))
        {
            return true;
        }
    }

    PACKAGE_LOADER loader = (PACKAGE_LOADER)SysLibrary::getPackageLoader(entry);
    return loader != NULL && isNewStyleIn((*loader)(), entry);
}


/**
 * Load an internal package into our list.  This does not
 * load a library, but links package routines ones already
 * contained inside the interpreter.
 *
 * @param name   Name of the package...this is probably "REXX" or "REXXUTIL".
 * @param p      The package descriptor with the method and function list.
 */
void PackageManager::loadInternalPackage(RexxString *name, RexxPackageEntry *p)
{
    // load up the package and add it to our cache
    LibraryPackage *package = new LibraryPackage(name, p);
    // have we already loaded this package?
    packages->put(package, name);
    LoadingBlock loading(package);
    // now process the package loading after we add this to the table.
    // This avoids a multi-threaded race condition resulting from the fact
    // we release the global resource lock when we call out to the package loader.
    package->loadPackage();
}


/**
 * Register an in-process library package.
 *
 * @param name   The name to register under.
 * @param p      The package table information.
 *
 * @return true if this was successfully registered, false if a package
 *         is already registered under the name.
 */
bool PackageManager::registerPackage(RexxString *name, RexxPackageEntry *p)
{
    // don't replace any already loaded packages
    if (packages->get(name) != OREF_NULL)
    {
        return false;
    }
    // handle like an internal package
    loadInternalPackage(name, p);
    return true;
}



/**
 * Get a function from the package-defined functions table.  If its library
 * is being loaded by another thread, wait until it is ready.
 *
 * @param name   The uppercase name of the function.
 *
 * @return The routine, or OREF_NULL if no package defines it.
 */
RoutineClass *PackageManager::getPackageRoutine(RexxString *name)
{
    RoutineClass *routine = (RoutineClass *)packageRoutines->get(name);
    if (routine != OREF_NULL && loadingLibraries != 0)
    {
        ProtectedObject p(name);
        while (routine != OREF_NULL && waitForRoutine(name, routine))
        {
            routine = (RoutineClass *)packageRoutines->get(name);
        }
    }
    return routine;
}


/**
 * If a routine belongs to a library that is being loaded by another thread,
 * wait until it has been loaded.
 *
 * @param name    The uppercase name of the routine.
 * @param routine The routine.
 *
 * @return true if we have waited, and the routine must be looked for again.
 */
bool PackageManager::waitForRoutine(RexxString *name, RoutineClass *routine)
{
    for (HashContents::TableIterator iterator = packages->iterator(); iterator.isAvailable(); iterator.next())
    {
        LibraryPackage *package = (LibraryPackage *)iterator.value();
        if (package->isLoading() && package->getRoutines() != OREF_NULL && package->getRoutines()->get(name) == routine)
        {
            return package->waitForLoading(ActivityManager::currentActivity);
        }
    }
    return false;
}


/**
 * Add a function to the package-defined functions table.
 *
 * @param name   The name of the function.
 * @param func
 */
void PackageManager::addPackageRoutine(RexxString *name, RoutineClass *func)
{
    packageRoutines->put(func, name);
}


/**
 * Process the basics of RxFuncAdd().  This will return 0 if the function can be
 * resolved and is callable, 1 otherwise.  If the target function is not in a
 * loadable package file, this will also do the global registration.
 *
 * @param name   The name of the registered function.
 * @param module The name of the library containing the function.
 * @param proc   The target procedure name (ignored if the target library
 *               is a self-loading one).
 *
 * @return 0 if the function registration worked and the function is callable.
 *         1 otherwise.
 *
 * @remarks  Note that we return TheFalseObject (0) if the function is resolved
 *           and callable and TheTrueObject (1) for failure.  This is because
 *           RxFuncAdd() directly returns this result. RxFuncAdd() is documented
 *           to return 0 on success and 1 on failure.
 */
RexxObject *PackageManager::addRegisteredRoutine(RexxString *name, RexxString *module, RexxString *proc)
{
    // make sure we're using uppercase name versions here.
    name = name->upper();
    ProtectedObject p1(name);

    // see if we have this one already, either from a package or previously loaded
    RoutineClass *func = getLoadedRoutine(name);

    // if we have this, then we can return it directly.
    if (func != OREF_NULL)
    {
        return TheFalseObject;
    }

    // see if this package is resolveable/loadable.
    LibraryPackage *package = loadLibrary(module);
    if (package != OREF_NULL)
    {
        // See if this is resolvable in this context.  If we got it,
        // return 0, the false object.
        return booleanObject(getLoadedRoutine(name) == OREF_NULL);
    }

    // ok, this is not a converted new-style package.  Now try registering the function and
    // resolving it in this process.  This will also add this to the local cache
    return booleanObject(resolveRoutine(name, module, proc) == OREF_NULL);
}


/**
 * Drop a registered function.
 *
 * @param name   Name of the registered function.
 *
 * @return True if this was deregistered from the global table, false
 *         otherwise.
 */
RexxObject *PackageManager::dropRegisteredRoutine(RexxString *name)
{
    // we register this using the uppercase name, so make sure we uppercase it
    // before looking in the tables.
    name = name->upper();
    // remove this from the local cache, then remove it from the global function
    // registration.
    registeredRoutines->remove(name);
    const char *functionName = name->getStringData();

    {
        UnsafeBlock releaser;
        // if this is a registered routine, removed it from the registered table
        registeredRoutines->remove(name);
        // just allow this to pass through to Rexxapi.  If this was truely registered
        // instead of loaded implicitly, this will remove the entry.  Otherwise, it will
        // return false.
        return booleanObject(RexxDeregisterFunction(functionName) != 0);
    }
}


/**
 * The query method backing RxFuncQuery().  This checks both
 * our local tables and the global tables to see if something
 * has been registered.
 *
 * @param name   Target name.
 *
 * @return True if the external function exists in our local tables or
 *         in the global registry.
 */
RexxObject *PackageManager::queryRegisteredRoutine(RexxString *name)
{
    // we register this using the uppercase name, so make sure we uppercase it
    // before looking in the tables.
    name = name->upper();
    // does this name exist in our table?
    if (getLoadedRoutine(name) != OREF_NULL)
    {
        return TheFalseObject;
    }

    const char *functionName = name->getStringData();
    {
        UnsafeBlock releaser;
        // just allow this to pass through to Rexxapi.  If this was truly registered
        // instead of loaded implicitly, it will find it.
        return booleanObject(RexxQueryFunction(functionName) != 0);
    }
}


/**
 * Unload all of the libraries loaded in this Rexx process.
 */
void PackageManager::unload()
{
    // traverse the package table, and force an unload for each library we've loaded up.
    for (HashContents::TableIterator iterator = packages->iterator(); iterator.isAvailable(); iterator.next())
    {
        // get the next package
        LibraryPackage *package = (LibraryPackage *)iterator.value();
        package->unload();
    }

    // now roll back to a copy of the image versions of these directories so we only
    // have the orignal image set once again
    packages = (StringTable *)imagePackages->copy();
    packageRoutines = (StringTable *)imagePackageRoutines->copy();
    registeredRoutines = (StringTable *)imageRegisteredRoutines->copy();
    loadedRequires = (StringTable *)imageLoadedRequires->copy();
}


/**
 * Attempt to call a native code function.  This will call either
 * new-style package functions or old-style registered functions.
 *
 * @param activity  The activity we're running under.
 * @param name      The target name of the routine.
 * @param arguments The function arguments.
 * @param argcount  The argument count.
 * @param result    The return result.
 *
 * @return true if we located and successfully called this function.  false
 *         means the function is not located as a native function.
 */
bool PackageManager::callNativeRoutine(Activity *activity, RexxString *name,
    RexxObject **arguments, size_t argcount, ProtectedObject &result)
{
    // all of our tables use uppercase names...make this a case-insensitive lookup
    name = name->upper();

    // package functions come first (the retired routines of the REXX package
    // included: only programs compiled by older releases get here for them)
    RoutineClass *function = getPackageRoutine(name);
    if (function != OREF_NULL)
    {
        function->call(activity, name, arguments, argcount, result);
        return true;
    }

    // now check for registered functions.  This will either return a cached value,
    // or resolve a routine for the first time and return the cached value.
    function = resolveRoutine(name);
    if (function != OREF_NULL)
    {
        function->call(activity, name, arguments, argcount, result);
        return true;
    }

    // not one of these
    return false;
}


/**
 * Retrieve a ::REQUIRES file.  This will cache the entries so
 * that the same requires entry is returned for every request.
 *
 * @param activity  The current activity.
 * @param shortName The short name of the package.
 * @param resolvedName
 *                  The fully resolved name of a potential package file.  The short
 *                  name is used for checking in the MacroSpace, the long name
 *                  is used for file searches.
 * @param result    The return package routine.
 *
 * @return The package routine (also returned in the result protected object).
 */
PackageClass *PackageManager::loadRequires(Activity *activity, RexxString *shortName, RexxString *resolvedName, Protected<PackageClass> &package)
{
    package = (PackageClass *)OREF_NULL;

    SecurityManager *manager = activity->getEffectiveSecurityManager();
    RexxObject *securityManager = OREF_NULL;

    // the security manager can replace the name with a new object, which
    // nothing else holds: protect it while we use it
    Protected<RexxString> checkedShortName = manager->checkRequiresAccess(shortName, securityManager);
    // no return means forbidden access to this name.  Just return
    // nothing
    if (checkedShortName.isNull())
    {
        return OREF_NULL;
    }
    shortName = checkedShortName;


    // first check this using the specified name.  Since we need to perform checks in the
    // macro space, it's possible this will be loaded under the simple name.  We'll need to check
    // table again using the fully resolved name afterward.

    package = checkRequiresCache(shortName, package);
    if (!package.isNull())
    {
        return package;
    }

    unsigned short macroPosition;    // a macrospace position marker

    // we need to look in the macrospace before we try checking for a file-based
    // requires.  The macrospace version uses the original name for all checks.  Once we
    // get to the file-based version, we switch to the full resolved name.
    bool checkMacroSpace;
    {
        UnsafeBlock releaser;   // don't hold the kernel lock while asking rxapi
        checkMacroSpace = RexxQueryMacro(shortName->getStringData(), &macroPosition) == 0;
    }
    if (checkMacroSpace && (macroPosition == RXMACRO_SEARCH_BEFORE))
    {
        return getMacroSpaceRequires(activity, shortName, package, securityManager);
    }

    // it's possible we don't have a file version of this
    if (resolvedName != OREF_NULL)
    {
        Protected<RexxString> checkedResolvedName = manager->checkRequiresAccess(resolvedName, securityManager);
        // no return means forbidden access to this name.  Just return
        // nothing
        if (checkedResolvedName.isNull())
        {
            return OREF_NULL;
        }
        resolvedName = checkedResolvedName;


        // now check again using the longer name
        package = checkRequiresCache(resolvedName, package);
        if (!package.isNull())
        {
            return package;
        }

        // load the file version of this.
        return getRequiresFile(activity, resolvedName, securityManager, package);
    }

    // do the macrospace after checks
    if (checkMacroSpace)
    {
        return getMacroSpaceRequires(activity, shortName, package, securityManager);
    }

    // nothing to return
    return OREF_NULL;
}


/**
 * Retrieve a ::REQUIRES file from the macrospace.
 *
 * @param activity The current activity.
 * @param name     The target name.
 * @param result   The returned Routine object for the package.
 * @param securityManager
 *                 A security manager to associated with the package.
 *
 * @return The located ::REQUIRES file.
 */
PackageClass *PackageManager::getMacroSpaceRequires(Activity *activity, RexxString *name, Protected<PackageClass> &package, RexxObject *securityManager)
{
    // unflatten the method and protect it
    Protected<RoutineClass> code = RexxActivation::getMacroCode(name);

    // getMacroCode asks rxapi without holding the kernel lock, so another
    // activity may have loaded the same package in the meantime: use that one
    if (checkRequiresCache(name, package) != OREF_NULL)
    {
        return package;
    }
    package = code->getPackage();

    if (securityManager != OREF_NULL)
    {
        package->setSecurityManager(securityManager);
    }

    // add this to our cache
    addToRequiresCache(name, package);
    return package;
}


/**
 * Retrieve a file version of a ::REQUIRES file.
 *
 * @param activity The current activity.
 * @param name     The fully resolved file name.
 * @param result   The return routine object.
 *
 * @return The loaded Package instance.
 */
PackageClass *PackageManager::getRequiresFile(Activity *activity, RexxString *name, RexxObject *securityManager, Protected<PackageClass> &package)
{
    // try to load this from a previously compiled source file or
    // translate it a new if not.
    Protected<PackageClass> newPackage = LanguageParser::createPackage(name);

    // the file is read without holding the kernel lock, so another activity
    // may have loaded the same file in the meantime.  A file is loaded only
    // once, so if that happened use the one already in the cache and drop ours
    // (its prolog has not run).
    if (checkRequiresCache(name, package) != OREF_NULL)
    {
        return package;
    }
    package = (PackageClass *)newPackage;

    if (securityManager != OREF_NULL)
    {
        package->setSecurityManager(securityManager);
    }

    // cache this instance
    addToRequiresCache(name, package);
    return package;
}


/**
 * Loade a requires file from an array source.  NOTE:  This is
 * not cached like the other requires files, nor is it loaded
 * from the cache.
 *
 * @param activity The current activity.
 * @param name     The package name
 * @param result   The returned package object.
 *
 * @return The returned package instance.
 */
PackageClass *PackageManager::loadRequires(Activity *activity, RexxString *name, ArrayClass *data, Protected<PackageClass> &package)
{
    package = LanguageParser::createPackage(name, data);
    return package;
}


/**
 * Load a requires file from an in-store source.  The package is
 * cached under its name like the other requires files, so that a
 * later ::REQUIRES of that name finds it, but strongly: a file
 * package that is garbage collected can be read again from its
 * file, this one cannot.
 *
 * @param activity The current activity.
 * @param name     The name given to the package.
 * @param result   The return routine object.
 *
 * @return The returned package instance.
 */
PackageClass *PackageManager::loadRequires(Activity *activity, RexxString *name, const char *data, size_t length, Protected<PackageClass> &package)
{
    // first check this using the specified name.
    package = checkRequiresCache(name, package);
    if (!package.isNull())
    {
        return package;
    }

    Protected<BufferClass> buffer = new_buffer(data, length);

    package = LanguageParser::createPackage(name, buffer);

    // cache the package instance, keeping it alive
    addToRequiresCache(name, package, false);
    return package;
}


/**
 * Check for a package already in the requires cache.
 *
 * @param name   The name of the target.
 *
 * @return The PackageClass instance, if any.
 */
PackageClass *PackageManager::checkRequiresCache(RexxString *name, Protected<PackageClass> &package)
{
    // first check this using the specified name.  Since we need to perform checks in the
    // macro space, it's possible this will be loaded under the simple name.  We'll need to check
    // table again using the fully resolved name afterward.
    RexxInternalObject *entry = loadedRequires->get(name);
    if (entry != OREF_NULL)
    {
        // a package loaded from in-store data is held directly (see
        // addToRequiresCache)
        if (!isOfClass(WeakReference, entry))
        {
            package = (PackageClass *)entry;
        }
        else
        {
            package = (PackageClass *)((WeakReference *)entry)->get();
        }
        // a package whose ::REQUIRES failed was never completely installed:
        // it needs to be loaded again
        if (!package.isNull() && !package->isRequiresFailed())
        {
            return package;
        }
        package = (PackageClass *)OREF_NULL;
        // this was garbage collected, or failed: remove it from the table
        loadedRequires->remove(name);
    }
    return OREF_NULL;
}


/**
 * Add a package to the requires cache
 *
 * @param name    The name of the package.
 * @param package The package we're caching
 * @param weak    true (the default): through a WeakReference, so
 *                that an unused package can be collected (and
 *                loaded again from its file when needed); false:
 *                the package itself, for one that cannot be loaded
 *                again (from in-store data).
 */
void PackageManager::addToRequiresCache(RexxString *name, PackageClass *package, bool weak)
{
    // we place the code in the package table so we have
    // access to it to run the prologue code in other instances
    // We also add this before running the prolog in case another
    // thread tries to load the same thing.
    if (weak)
    {
        WeakReference *ref = new WeakReference(package);
        loadedRequires->put(ref, name);
    }
    else
    {
        loadedRequires->put(package, name);
    }
}


/**
 * Resolve an entry point for a package method entry (used on a
 * restore or reflatten);
 *
 * @param name   Name of the target method.
 *
 * @return The target entry point.
 */
PNATIVEMETHOD PackageManager::resolveMethodEntry(RexxString *packageName, RexxString *name)
{
    LibraryPackage *package = loadLibrary(packageName);

    // if no entry, something bad has gone wrong
    if (package == NULL)
    {
        reportException(Error_Execution_library_method, name, packageName);
    }
    return package->resolveMethodEntry(name);
}


/**
 * Resolve an entry point for a package function entry (used on
 * a restore or reflatten);
 *
 * @param name   Name of the target function.
 *
 * @return The target entry point.
 */
PNATIVEROUTINE PackageManager::resolveRoutineEntry(RexxString *packageName, RexxString *name)
{
    LibraryPackage *package = loadLibrary(packageName);

    // if no entry, something bad has gone wrong
    if (package == NULL)
    {
        reportException(Error_Execution_library_method, name, packageName);
    }
    return package->resolveRoutineEntry(name);
}


/**
 * Resolve an entry point for a package function entry (used on
 * a restore or reflatten);
 *
 * @param name   Name of the target function.
 *
 * @return The target entry point.
 */
PREGISTEREDROUTINE PackageManager::resolveRegisteredRoutineEntry(RexxString *packageName, RexxString *name)
{
    // if there's no package name, then this is stored in raw name form (I don't believe this should
    // ever happen....but.
    if (packageName == OREF_NULL)
    {
        REXXPFN entry = NULL;

        const char *functionName = name->getStringData();
        {
            UnsafeBlock releaser;
            // now go resolve this entry pointer
            RexxResolveRoutine(functionName, &entry);
        }

        // this is a failure
        if (entry == NULL)
        {
            reportException(Error_Execution_library_routine, name);
        }
        return (PREGISTEREDROUTINE)entry;
    }
    else
    {
        LibraryPackage *package = loadLibrary(packageName);

        // if no entry, something bad has gone wrong
        if (package == NULL)
        {
            reportException(Error_Execution_library_routine, name, packageName);
        }
        return package->resolveRegisteredRoutineEntry(name);
    }
}
