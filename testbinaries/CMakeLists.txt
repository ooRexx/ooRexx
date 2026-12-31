#/*----------------------------------------------------------------------------*/
#/*                                                                            */
#/* Copyright (c) 2014-2026 Rexx Language Association. All rights reserved.    */
#/*                                                                            */
#/* This program and the accompanying materials are made available under       */
#/* the terms of the Common Public License v1.0 which accompanies this         */
#/* distribution. A copy is also available at the following address:           */
#/* https://www.oorexx.org/license.html                                        */
#/*                                                                            */
#/* Redistribution and use in source and binary forms, with or                 */
#/* without modification, are permitted provided that the following            */
#/* conditions are met:                                                        */
#/*                                                                            */
#/* Redistributions of source code must retain the above copyright             */
#/* notice, this list of conditions and the following disclaimer.              */
#/* Redistributions in binary form must reproduce the above copyright          */
#/* notice, this list of conditions and the following disclaimer in            */
#/* the documentation and/or other materials provided with the distribution.   */
#/*                                                                            */
#/* Neither the name of Rexx Language Association nor the names                */
#/* of its contributors may be used to endorse or promote products             */
#/* derived from this software without specific prior written permission.      */
#/*                                                                            */
#/* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS        */
#/* "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT          */
#/* LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS          */
#/* FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT   */
#/* OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,      */
#/* SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED   */
#/* TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,        */
#/* OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY     */
#/* OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING    */
#/* NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS         */
#/* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.               */
#/*                                                                            */
#/*----------------------------------------------------------------------------*/

#/*----------------------------------------------------------------------------*/
#/* Global settings                                                            */
#/*----------------------------------------------------------------------------*/
cmake_minimum_required (VERSION 2.8.12...99.99)

#/*----------------------------------------------------------------------------*/
#/* Project settings                                                           */
#/*----------------------------------------------------------------------------*/
project (oorexxtest)

# On the platforms that run inside a host there is no dlopen: the libraries
# are linked into a test build of the rexx executable instead
if (ORX_WASM)
   include(${PROJECT_SOURCE_DIR}/platform/hosted/TestLibrariesHosted.cmake)
   return()
endif ()

# handy macro for generating test executable targets
macro (generate_test_library target extension)
   if (WIN32 AND ${ARGC} GREATER 2)
     set (PLATFORM_EXTRA  ${PROJECT_SOURCE_DIR}/${target}.def)
   endif ()
   add_library(${target} SHARED
      ${PLATFORM_EXTRA}
      ${PROJECT_SOURCE_DIR}/${target}.${extension})
   # Include file definition
   target_include_directories(${target} PUBLIC
               ${build_api_dir}
               ${build_api_platform_dir})
   # Extra link library definitions
   target_link_libraries(${target} rexx rexxapi)
endmacro (generate_test_library)

generate_test_library(orxfunction cpp)
generate_test_library(orxmethod cpp)
generate_test_library(orxclassic cpp)
generate_test_library(orxheader c)
generate_test_library(orxclassic1 c def)
# TestCallBackThread starts a thread
if (NOT WIN32)
   find_package(Threads REQUIRED)
   target_link_libraries(orxclassic1 Threads::Threads)
endif ()
# An error in a RexxCallBack call ends TestCallBack by unwinding through it,
# which needs unwind tables in this C code: 32-bit ARM does not generate
# them by default, and the process aborts (std::terminate)
if (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
   target_compile_options(orxclassic1 PRIVATE -funwind-tables)
endif ()


# this library is linked to other test libraries
if (WIN32)
  set (PLATFORM_EXTRA  ${PROJECT_SOURCE_DIR}/orxexits.def)
endif ()
add_library(orxexits SHARED
   ${PLATFORM_EXTRA}
   ${PROJECT_SOURCE_DIR}/orxclassicexits.cpp
   ${PROJECT_SOURCE_DIR}/orxinstance.cpp)
# Include file definition
target_include_directories(orxexits PUBLIC
            ${build_api_dir}
            ${build_api_platform_dir})
# Extra link library definitions
target_link_libraries(orxexits rexx rexxapi)

# this library has the orxexits dependency
add_library(orxinvocation SHARED
   ${PROJECT_SOURCE_DIR}/orxinvocation.cpp)
# Include file definition
target_include_directories(orxinvocation PUBLIC
            ${build_api_dir}
            ${build_api_platform_dir})
# Extra link library definitions
target_link_libraries(orxinvocation orxexits rexx rexxapi)

add_executable(rexxinstance
   ${PROJECT_SOURCE_DIR}/rexxinstance.cpp)
# Include file definition
target_include_directories(rexxinstance PUBLIC
            ${build_api_dir}
            ${build_api_platform_dir})
# Extra link library definitions
target_link_libraries(rexxinstance orxexits rexx rexxapi)

# Creates and terminates interpreter instances from several threads at once.
# Not driven by the test framework: it has to run as its own process, because
# what it exercises is process-wide interpreter startup. See the file header.
add_executable(provoke_locks
   ${PROJECT_SOURCE_DIR}/provoke_locks.cpp)
# Include file definition
target_include_directories(provoke_locks PUBLIC
            ${build_api_dir}
            ${build_api_platform_dir})
# Extra link library definitions
find_package(Threads REQUIRED)
target_link_libraries(provoke_locks rexx rexxapi ${CMAKE_THREAD_LIBS_INIT})
# the Rexx program it drives has to sit next to the executable
configure_file(${PROJECT_SOURCE_DIR}/provoke_locks.rex
               ${CMAKE_BINARY_DIR}/bin/provoke_locks.rex COPYONLY)

# Terminate() after the creating thread called DetachThread() (bug #2107).
# Run by ProcessInvocation.testGroup as its own process, with a watchdog,
# so that a hang fails the test instead of stopping the test suite.
add_executable(detach_root_terminate
   ${PROJECT_SOURCE_DIR}/detach_root_terminate.cpp)
# Include file definition
target_include_directories(detach_root_terminate PUBLIC
            ${build_api_dir}
            ${build_api_platform_dir})
# Extra link library definitions
target_link_libraries(detach_root_terminate rexx rexxapi ${CMAKE_THREAD_LIBS_INIT})

# The loader and the unloader of a library (bug #2303). Run by
# ProcessInvocation.testGroup as its own process, with a watchdog, like
# detach_root_terminate.
add_executable(library_loading
   ${PROJECT_SOURCE_DIR}/library_loading.cpp)
# Include file definition
target_include_directories(library_loading PUBLIC
            ${build_api_dir}
            ${build_api_platform_dir})
# Extra link library definitions
target_link_libraries(library_loading rexx rexxapi ${CMAKE_THREAD_LIBS_INIT})

