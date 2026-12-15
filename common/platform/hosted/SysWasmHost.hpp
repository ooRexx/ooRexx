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
 * WebAssembly builds (ORX_WASM: Emscripten or WASI): what the interpreter
 * asks of the host that runs it, and what it gives the host.
 *
 * The host functions below are weak symbols.  A runtime that has the
 * facility defines them (the Emscripten build, under Node, with JavaScript;
 * a WASI build with functions imported from its host); in a runtime that
 * defines none they are NULL, and the interpreter does without: commands
 * fail as unknown (FAILURE, RC 127, after the commands it handles itself,
 * such as CD and EXPORT), and .RexxInfo~executable is .nil.
 */
#ifndef Included_SysWasmHost
#define Included_SysWasmHost

#if defined(ORX_WASM)

#include <stddef.h>

// a function of the interpreter that the host calls, exported under its
// own name
#define ORX_WASM_EXPORT(name) __attribute__((used, export_name(#name)))

// flags for orxWasmCommandRun()
#define WASM_CMD_INPUT      1      // input: inputLength bytes at input
#define WASM_CMD_OUTPUT     2      // collect the output (orxWasmCommandResultCopy(0))
#define WASM_CMD_ERROR      4      // collect the error output (orxWasmCommandResultCopy(1))
#define WASM_CMD_SAME       8      // OUTPUT and ERROR to the same target, interleaved
#define WASM_CMD_VERBATIM  16      // Windows host: argv as it is (cmd.exe /s /c "...")

// orxWasmCommandRun(): the host has no processes
#define WASM_CMD_NO_PROCESSES  (-100000)
// orxWasmCommandRun(): the command could not be started (not found)
#define WASM_CMD_NOT_STARTED   (-100001)

extern "C"
{
/**
 * Run a command as a process of the host and wait for it.  Without the
 * flags its standard streams are the interpreter's.
 *
 * @param argv   The program and its arguments (NULL-terminated).
 * @param envp   The environment (NULL-terminated "name=value" strings).
 * @param cwd    The current directory, or NULL.
 * @param input  The input, with WASM_CMD_INPUT.
 * @param inputLength Its length.
 * @param flags  WASM_CMD_* flags.
 *
 * @return The exit status (>= 0), -signal if a signal ended it,
 *         WASM_CMD_NOT_STARTED if the command could not be started (127
 *         is taken as that too, as before, on a host with a Unix shell),
 *         or WASM_CMD_NO_PROCESSES.
 */
int orxWasmCommandRun(char **argv, char **envp, const char *cwd,
                      const char *input, int inputLength, int flags) __attribute__((weak));
// the length of the output (which 0) or error output (1) collected by the
// last orxWasmCommandRun() of this thread
int orxWasmCommandResultLength(int which) __attribute__((weak));
// copy it to buf and drop it
void orxWasmCommandResultCopy(int which, char *buf) __attribute__((weak));

/**
 * The full path of the program that runs Rexx programs here (what a native
 * build finds in /proc/self/exe), into buf; 0 if there is none or it does
 * not fit.  .RexxInfo~executable.
 */
int orxWasmExecutablePath(char *buf, int size) __attribute__((weak));
/**
 * The directory of the interpreter's files (rexx.img, the extensions'
 * classes), with a trailing slash, into buf; 0 if there is none or it does
 * not fit.  .RexxInfo~libraryPath.
 */
int orxWasmLibraryDirectory(char *buf, int size) __attribute__((weak));
/**
 * The name of what runs Rexx here, for PARSE SOURCE and .RexxInfo~platform:
 * one word in uppercase that lives as long as the process (JAVA, NODE,
 * BROWSER...).  The same module may run on several hosts, so this is asked
 * at run time; NULL, or no function, is the name of the build's target.
 */
const char *orxWasmPlatformName() __attribute__((weak));
/**
 * The wall clock, when the host has a finer one than the C library's: the
 * seconds since the epoch and the nanoseconds of the current second.
 */
void orxWasmRealtime(long long *seconds, long long *nanoseconds) __attribute__((weak));
/**
 * realpath(), when the host's file names are not what the C library's takes:
 * 1 and the resolved name in buf, 0 if the name does not exist or the result
 * does not fit, -1 if the C library's realpath() is the one to use.
 */
int orxWasmRealPath(const char *name, char *buf, int size) __attribute__((weak));
/**
 * A host whose file names are its own (SysFileSystemHosted.hpp): whether an
 * existing file is hidden (Windows: its hidden attribute).  1 hidden, 0 not
 * hidden, -1 the host cannot tell (NULL, or -1: not hidden).
 */
int orxWasmFileHidden(const char *name) __attribute__((weak));
/**
 * A host whose file names are its own (Windows): the attributes of an
 * existing file, for SysFileTree, as the bits ORX_WASM_ATTRIBUTE_*; -1 the
 * host cannot tell (NULL: never).  A host may remember those of the other
 * files of the directory when it is asked about one: a NULL name has it
 * forget them (SysFileTree asks so before a search, and after it sets them).
 */
int orxWasmFileAttributes(const char *name) __attribute__((weak));
/**
 * The same, to set them: 1 set, 0 the host could not (as natively, the file
 * keeps what it has), -1 the host cannot set them (NULL: never).
 */
int orxWasmSetFileAttributes(const char *name, int attributes) __attribute__((weak));
#define ORX_WASM_ATTRIBUTE_ARCHIVE  1
#define ORX_WASM_ATTRIBUTE_HIDDEN   2
#define ORX_WASM_ATTRIBUTE_READONLY 4
#define ORX_WASM_ATTRIBUTE_SYSTEM   8
/**
 * A host whose file names are its own: the last name of an existing file as
 * the file system stores it, when its directory does not list it as it is
 * written (Windows: the long name of an 8.3 name, "Program Files" for PROGRA~1).
 * 1 and that name, without its directory, in buf; 0 if the host cannot tell
 * or it does not fit (NULL: the name as it is written).
 */
int orxWasmStoredName(const char *name, char *buf, int size) __attribute__((weak));
/**
 * A host whose file names are its own (Windows): whether the directory of a
 * name (the name itself, if it is a directory; else the nearest directory
 * that exists above it) tells its names apart by case.  1 it does, 0 it does
 * not, -1 the host cannot tell (NULL: never).
 */
int orxWasmCaseSensitive(const char *name) __attribute__((weak));
/**
 * Whether two names are the same existing file, when the host knows better
 * than by their names: 1 the same, 0 not (or one does not exist), -1 the
 * host cannot tell (NULL: never): their names are compared then.
 */
int orxWasmSameFile(const char *name1, const char *name2) __attribute__((weak));
/**
 * open() with a sharing mode, for a host that has them (Windows): the file
 * named, with the C library's open() flags and mode, and share one of
 * SysFile.hpp's RX_SH_DENYRW, RX_SH_DENYWR, RX_SH_DENYRD, RX_SH_DENYNO
 * (Windows' _SH_* values).  A descriptor of the C library's; -1 with errno
 * set (a sharing violation is EACCES, as natively); -2 to use the C
 * library's open() (NULL: always).  SysFile::open().
 */
int orxWasmOpen(const char *name, int flags, int mode, int share) __attribute__((weak));
// 1 if the names of the host's environment variables are case-insensitive
// (the environment then has them in upper case)
int orxWasmEnvironmentCaseless() __attribute__((weak));
// 0 if a signal of the host (orxWasmSignal(), below) does not end a sleep
int orxWasmSignalEndsSleeps() __attribute__((weak));
// the stack size of a new thread, for the one the interpreter asks for
// (NULL: the one asked for)
size_t orxWasmThreadStackSize(size_t requested) __attribute__((weak));
// the interpreter has set its signal handlers: a host that sends its
// signals itself (orxWasmSignal()) may start doing so (NULL: nothing)
void orxWasmStartSignals(void) __attribute__((weak));
/**
 * 1 if the host's native stack is running low on the calling thread.  In
 * WebAssembly the call frames live on the host's stack, not in linear
 * memory, so the interpreter's own check (Activity::checkStackSpace()) does
 * not see them; with this it raises Error 11 while there is still room to
 * handle it.  "Low" should leave room for a SYNTAX trap handler, about a
 * quarter of the stack (NULL: never low).
 */
int orxWasmNativeStackLow(void) __attribute__((weak));
// the end of line of the host's text files, which LINEOUT writes and
// .endOfLine and .RexxInfo~endOfLine are ("\r\n" on a Windows host; NULL, or
// no function: "\n")
const char *orxWasmLineEnd(void) __attribute__((weak));
/**
 * Tells the host what the calling thread is doing, for a host that shows the
 * interpreter's output by kind (a page: the browser runtime).  which = 0: the
 * kind of what it writes to standard output and error (0 plain, 1 trace
 * output, 2 an error message); which = 1: 1 while it reads interactive
 * debug input.  A value < 0 only asks.  Returns the previous value; the
 * marks are per thread (NULL: nothing marked).
 */
int orxWasmOutputMark(int which, int value) __attribute__((weak));
/**
 * What the host says about itself, for SysVersion() and wasmsystem.cls: 1 and
 * the answer to key in buf (possibly empty), 0 if the host has no answer for
 * key or the answer does not fit (NULL: no answer for any key).  The keys:
 *   "sysversion"      SysVersion(): the outermost system a program can reach
 *                     (what native ooRexx says there, "BROWSER" in a browser)
 *   "runtime"         what runs the module (V8, SpiderMonkey, Endive...)
 *   "runtimeversion"  its version
 *   "hostversion"     the version of the host that PARSE SOURCE names
 *   "user"            the user the process runs as, "name\nhome\nshell": a
 *                     build whose C library has no passwd database (WASI)
 *                     gives it to getpwuid() and getpwnam(), for USERID()
 *                     and "~" (Emscripten's build asks Node itself)
 */
int orxWasmHostInfo(const char *key, char *buf, int size) __attribute__((weak));
/**
 * A host whose system has error codes of its own (Windows): the text for one,
 * without an end of line, into buf (empty: it has none, or it does not fit).
 * 1, or 0 if the host cannot tell (NULL: never).  SysGetErrorText().
 */
int orxWasmErrorText(int code, char *buf, int size) __attribute__((weak));
/**
 * A host whose files have a creation time (Windows): that of an existing
 * file, in seconds since the epoch.  1, or 0 if the host cannot tell (NULL:
 * files have none).  SysGetFileDateTime().
 */
int orxWasmFileCreationTime(const char *name, long long *seconds) __attribute__((weak));
/**
 * The next key pressed at the terminal of the standard input, without waiting
 * for the end of the line, for a C library that cannot set the terminal:
 * one byte of it (0 to 255; what follows is the next key), -1 at the end of
 * the input, or -2 to do as the C library does (NULL: always).  SysGetKey().
 */
int orxWasmReadKey(int echo) __attribute__((weak));
}

// A host whose file names, command shell or RexxAPI daemon are its own says
// so through objects: HostFileNames (SysFileSystemHosted.hpp), HostShell
// (SystemCommandsHosted.hpp), HostApiDaemon (SysHostApiDaemon.hpp); one whose
// system is its own, HostRexxUtil (SysRexxUtilHosted.hpp).

// The interpreter gives the host (SystemInterpreter.cpp):
//   int orxWasmSignal(int sig): what a native signal handler does for SIGINT,
//   SIGTERM or SIGHUP (a HALT in every activity, sleeps end with EINTR);
//   the host calls it, from any thread, when it gets such a signal.

#endif
#endif
