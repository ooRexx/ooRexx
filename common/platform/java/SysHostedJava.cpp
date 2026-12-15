/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/*----------------------------------------------------------------------------*/
/* JAVA's answers to platform/hosted, where the interpreter's
   platform code asks the host what differs between hosts. On a JVM on Windows: file
   names as Windows has them, cmd.exe as the shell, and an environment whose names do
   not differ by case (the launcher gives them in upper case: Run.java). On any other
   system nothing, which is Unix's way.

   The objects are platform/hosted's own (windowsHostFileNames(), windowsHostShell()); how their
   names reach WASI is in SysFileCallsJava.cpp. */
#include "SysFileSystemHosted.hpp"
#include "SysRexxUtilHosted.hpp"
#include "SystemCommandsHosted.hpp"

extern "C" int orx_wasi_windows(void);

HostFileNames *orxWasmFileNames()
{
    return orx_wasi_windows() ? windowsHostFileNames() : NULL;
}

HostShell *orxWasmShell()
{
    return orx_wasi_windows() ? windowsHostShell() : NULL;
}

HostRexxUtil *orxWasmRexxUtil()
{
    return orx_wasi_windows() ? windowsHostRexxUtil() : NULL;
}

extern "C" int orxWasmEnvironmentCaseless()
{
    return orx_wasi_windows();
}

// the end of line of a Windows host's text files (SysWasmHost.hpp): what LINEOUT
// writes, .endOfLine and .RexxInfo~endOfLine; elsewhere Unix's
extern "C" const char *orxWasmLineEnd(void)
{
    return orx_wasi_windows() ? "\r\n" : NULL;
}
