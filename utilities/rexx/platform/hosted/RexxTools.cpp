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
/**
 * The tools linked into the rexx executable on the platforms that run inside
 * a host, where there is one executable: rexx --orx-wasm-TOOL arguments.
 */

#include <string.h>

// rexxc, rxqueue and rxsubcom are linked into the WASM rexx executable
// (multi-call, see utilities/rexx/platform/hosted/rexxc-main.cpp)
int orxWasmRexxcMain(int argc, char **argv);
int orxWasmRxqueueMain(int argc, char **argv);
int orxWasmRxsubcomMain(int argc, char **argv, char **envp);
extern char **environ;
// the host's RexxAPI daemon, run as a process of its own: rexx --orx-wasm-rxapi
// (SysHostApiDaemon.hpp); a weak symbol, NULL where the host has no daemon
int orxWasmRxapiMain() __attribute__((weak));
// the host's embedded mode, where a program of the host's creates and uses
// interpreter instances in this process: rexx --orx-wasm-embedded (the JVM's,
// utilities/rexx/platform/java/RexxEmbeddedJava.cpp); a weak symbol, NULL where
// the host has none
int orxWasmEmbeddedMain() __attribute__((weak));
// more tools a particular build links in (the test builds: the test suite's
// rexxinstance and detach_root_terminate, testbinaries/platform/hosted/
// TestToolsHosted.cpp); a weak symbol, NULL in the builds that have none.
// Returns true, with the tool's return code in *rc, if it knows the tool.
extern "C" bool orxWasmExtraTool(const char *tool, int argc, char **argv, int *rc) __attribute__((weak));


/**
 * Run the tool that the first argument names, if it names one.
 *
 * @param argc   The argument count of main().
 * @param argv   The arguments of main().
 * @param rc     The tool's return code.
 *
 * @return true if a tool ran.
 */
bool orxWasmTool(int argc, char **argv, int *rc)
{
    if (argc > 1 && strncmp(argv[1], "--orx-wasm-", 11) == 0)
    {
        const char *tool = argv[1] + 11;
        argv[1] = argv[0];
        if (strcmp(tool, "rexxc") == 0)
        {
            *rc = orxWasmRexxcMain(argc - 1, argv + 1);
            return true;
        }
        if (strcmp(tool, "rxqueue") == 0)
        {
            *rc = orxWasmRxqueueMain(argc - 1, argv + 1);
            return true;
        }
        if (strcmp(tool, "rxsubcom") == 0)
        {
            *rc = orxWasmRxsubcomMain(argc - 1, argv + 1, environ);
            return true;
        }
        if (strcmp(tool, "rxapi") == 0 && orxWasmRxapiMain != NULL)
        {
            *rc = orxWasmRxapiMain();
            return true;
        }
        if (strcmp(tool, "embedded") == 0 && orxWasmEmbeddedMain != NULL)
        {
            *rc = orxWasmEmbeddedMain();
            return true;
        }
        if (orxWasmExtraTool != NULL && orxWasmExtraTool(tool, argc - 1, argv + 1, rc))
        {
            return true;
        }
        argv[1] = (char *)tool - 11;           // unknown: leave it to Rexx
    }
    return false;
}
