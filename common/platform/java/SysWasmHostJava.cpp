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
/*
 * The host functions of SysWasmHost.hpp (weak symbols in the interpreter),
 * defined for the JVM (ORX_WASM_HOST=java): each one calls a function the
 * Java launcher gives the module (import module "rexxjvm").
 *
 * External commands run as processes of the JVM's host (ProcessBuilder);
 * .RexxInfo~executable and ~libraryPath come from the launcher.
 * Below them, the real process ids, and the connections to the Rexx API
 * server shared between processes.
 * The contract (arguments, flags, return values) is SysWasmHost.hpp's.
 */

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <sys/resource.h>
#include <pthread.h>
#include <stdlib.h>

extern "C"
{

#define RXJ_IMPORT(name) __attribute__((import_module("rexxjvm"), import_name(#name)))

RXJ_IMPORT(command_run)
int rxj_command_run(char **argv, char **envp, const char *cwd,
                    const char *input, int inputLength, int flags);
RXJ_IMPORT(command_result_length)
int rxj_command_result_length(int which);
RXJ_IMPORT(command_result_copy)
void rxj_command_result_copy(int which, char *buf);
RXJ_IMPORT(executable_path)
int rxj_executable_path(char *buf, int size);
RXJ_IMPORT(library_directory)
int rxj_library_directory(char *buf, int size);
RXJ_IMPORT(process_id)
int rxj_process_id(int parent);
RXJ_IMPORT(process_group)
int rxj_process_group(int pid);
RXJ_IMPORT(process_priority)
int rxj_process_priority(void);
RXJ_IMPORT(process_set_priority)
int rxj_process_set_priority(int nice);
RXJ_IMPORT(process_usage)
int rxj_process_usage(int64_t *usage);
RXJ_IMPORT(process_umask)
int rxj_process_umask(int launcher);
RXJ_IMPORT(read_key)
int rxj_read_key(int echo);
RXJ_IMPORT(error_text)
int rxj_error_text(int code, char *buf, int size);
RXJ_IMPORT(api_available)
int rxj_api_available(void);
RXJ_IMPORT(api_connect)
int rxj_api_connect(const char *service);
RXJ_IMPORT(api_listen)
int rxj_api_listen(const char *service);
RXJ_IMPORT(api_accept)
int rxj_api_accept(int handle);
RXJ_IMPORT(api_read)
int rxj_api_read(int handle, void *buf, int size);
RXJ_IMPORT(api_write)
int rxj_api_write(int handle, const void *buf, int size);
RXJ_IMPORT(api_close)
void rxj_api_close(int handle);
RXJ_IMPORT(api_start_server)
int rxj_api_start_server(void);
RXJ_IMPORT(signal_wait)
int rxj_signal_wait(int last);
RXJ_IMPORT(host_info)
int rxj_host_info(const char *key, char *buf, int size);

int orxWasmCommandRun(char **argv, char **envp, const char *cwd,
                      const char *input, int inputLength, int flags)
{
    return rxj_command_run(argv, envp, cwd, input, inputLength, flags);
}

int orxWasmCommandResultLength(int which)
{
    return rxj_command_result_length(which);
}

void orxWasmCommandResultCopy(int which, char *buf)
{
    rxj_command_result_copy(which, buf);
}

int orxWasmExecutablePath(char *buf, int size)
{
    return rxj_executable_path(buf, size);
}

int orxWasmLibraryDirectory(char *buf, int size)
{
    return rxj_library_directory(buf, size);
}

/* SysVersion() and wasmsystem.cls (SysWasmHost.hpp): "sysversion" what native ooRexx
   says on the JVM's system, "runtime" Endive, "runtimeversion" its version,
   "hostversion" the JVM's (Host.java, hostInfo) */
int orxWasmHostInfo(const char *key, char *buf, int size)
{
    return rxj_host_info(key, buf, size);
}

/* PARSE SOURCE and .RexxInfo~platform: who runs the interpreter. This module
   imports the JVM host's functions (rexxj), so it runs nowhere else. */
const char *orxWasmPlatformName(void)
{
    return "JAVA";
}

/* The real process ids (libwasi-emulated-getpid's getpid() is a constant:
   every process would be the same session of the shared API server). */
pid_t getpid(void)
{
    static pid_t pid = 0;
    if (pid == 0)
    {
        pid = (pid_t)rxj_process_id(0);
    }
    return pid;
}

pid_t getppid(void)
{
    return (pid_t)rxj_process_id(1);
}

/* RexxUtil's questions about the process (SysQueryProcess(), SysSetPriority()):
   those of the process that runs the program, the JVM.  What the launcher cannot
   tell is an error, never a value (common/platform/wasi/SysWasiCompat.cpp). */
pid_t getpgid(pid_t pid)
{
    int group = rxj_process_group((int)(pid == 0 ? getpid() : pid));
    if (group < 0)
    {
        errno = ENOTSUP;
    }
    return (pid_t)group;
}

/* any other process, group or user is not told */
static bool rxj_this_process(int which, unsigned int who)
{
    if (which == PRIO_PROCESS && (who == 0 || who == (unsigned int)getpid()))
    {
        return true;
    }
    errno = ENOTSUP;
    return false;
}

/* a nice value, -20 to 20, or 100: it cannot tell */
int getpriority(int which, unsigned int who)
{
    if (!rxj_this_process(which, who))
    {
        return -1;
    }
    int nice = rxj_process_priority();
    if (nice == 100)
    {
        errno = ENOTSUP;
        return -1;
    }
    return nice;
}

/* the launcher's answer: 0, set; 1, not permitted; 2, not allowed to raise it;
   any other, it cannot */
int setpriority(int which, unsigned int who, int priority)
{
    if (!rxj_this_process(which, who))
    {
        return -1;
    }
    int rc = rxj_process_set_priority(priority);
    if (rc == 0)
    {
        return 0;
    }
    errno = rc == 1 ? EPERM : rc == 2 ? EACCES : ENOTSUP;
    return -1;
}

/* the user and system CPU times, in microseconds, the peak of the resident memory
   in the units of the host's getrusage(), the swaps and the signals */
int orx_wasi_getrusage(int who, struct orx_wasi_rusage *usage)
{
    int64_t told[5];
    if (who != RUSAGE_SELF || rxj_process_usage(told) != 1)
    {
        errno = ENOTSUP;
        return -1;
    }
    memset(usage, 0, sizeof(*usage));
    usage->ru_utime.tv_sec = (time_t)(told[0] / 1000000);
    usage->ru_utime.tv_usec = (suseconds_t)(told[0] % 1000000);
    usage->ru_stime.tv_sec = (time_t)(told[1] / 1000000);
    usage->ru_stime.tv_usec = (suseconds_t)(told[1] % 1000000);
    usage->ru_maxrss = (long)told[2];
    usage->ru_nswap = (long)told[3];
    usage->ru_nsignals = (long)told[4];
    return 0;
}

int orx_wasi_process_umask(void)
{
    return rxj_process_umask(0);
}

/* SysGetKey() and SysGetErrorText() (SysWasmHost.hpp) */
int orxWasmReadKey(int echo)
{
    return rxj_read_key(echo);
}

int orxWasmErrorText(int code, char *buf, int size)
{
    return rxj_error_text(code, buf, size);
}

/* The shared Rexx API server's connections (rexxapi/common/platform/java/
   SysJavaConnection.hpp), over the launcher's Unix domain sockets. */
int orxWasiApiAvailable(void) { return rxj_api_available(); }
int orxWasiApiConnect(const char *service) { return rxj_api_connect(service); }
int orxWasiApiListen(const char *service) { return rxj_api_listen(service); }
int orxWasiApiAccept(int handle) { return rxj_api_accept(handle); }
long orxWasiApiRead(int handle, void *buf, size_t size)
{
    return rxj_api_read(handle, buf, size > 0x40000000 ? 0x40000000 : (int)size);
}
long orxWasiApiWrite(int handle, const void *buf, size_t size)
{
    return rxj_api_write(handle, buf, (int)size);
}
void orxWasiApiClose(int handle) { rxj_api_close(handle); }
int orxWasiApiStartServer(void) { return rxj_api_start_server(); }

/* The host's signals (SystemInterpreter.cpp's hook, called when the
   interpreter starts): a thread that waits in the launcher for the next
   SIGINT, SIGTERM or SIGHUP it gets and posts it as natively, with the
   interpreter's orxWasmSignal() (a HALT in every activity, sleeps ended).
   Calling the export from a thread of the JVM's own would have no stack or
   thread-local storage of its own in the module: this is a thread of the
   program. rxj_signal_wait() returns -1 when the launcher gives no signals
   (a tool, or a JVM without sun.misc.Signal): the thread ends. It is told what
   the last signal did: 1 a HALT posted, 0 the previous HALT still unseen by the
   program, -1 none yet; with 0 the launcher ends the process as the signal's
   default action would (a program that does not see its HALTs is hung: a
   second SIGTERM or Ctrl-C ends it; natively only SIGKILL would). */
int orxWasmSignal(int sig);

static void *orx_wasi_signal_thread(void *unused)
{
    (void)unused;
    int last = -1;
    for (;;)
    {
        int sig = rxj_signal_wait(last);
        if (sig < 0)
        {
            return NULL;
        }
        last = orxWasmSignal(sig);
    }
}

void orxWasiStartSignals(void)
{
    static int started = 0;
    if (started)
    {
        return;
    }
    started = 1;
    pthread_t t;
    if (pthread_create(&t, NULL, orx_wasi_signal_thread, NULL) == 0)
    {
        pthread_detach(t);
    }
}

/* The C stack of the threads the interpreter creates (activities: START,
   REPLY, early reply of a method) and of the threads that run Rexx for Java
   (RexxEmbeddedJava.cpp's workers). Natively a new activity gets the stack size
   of the thread that creates it, 8 MB natively, which Linux only
   reserves; under WASI pthread_create takes it with malloc from the linear
   memory, and Chicory backs every page of it with Java heap as soon as the
   memory grows: 8 MB per live thread, and at most ~240 threads in the 2 GB
   the module may have. A Rexx call level takes ~80 bytes of this stack under
   WASI (~370 natively: Chicory's frames are on the Java stack), so 512 KB
   gives a thread ~5,900 levels of Rexx recursion (natively ~22,500 with
   8 MB; ooRexx's suite expects at least 5,000 on any thread, CALL.testGroup,
   #2106: 256 KB, the default until r13514, gave ~2,660) and room for ~4,000
   live threads (BSF4ooRexx's rgf_multithreading has 2,601 live at once in
   its heavier case).
   Rexx recursion is checked against the stack (Activity::checkStackSpace,
   error 11), so running out of it is an ordinary error. REXXJVM_THREADSTACK overrides the default: bytes, or
   with a K or M suffix (1M, 2M); at least 128K, at most 256M (the
   launcher sets it from -Drexxjvm.threadstack, RunWasm.java). The main
   thread has 2 MB (-z stack-size, wasm-wasi.cmake): with 8 MB its ~104,000 levels could exhaust
   the Java stack under them (256 MB, Run.STACK) before error 11. */
#define ORX_WASI_THREAD_STACK_DEFAULT (512 * 1024)
#define ORX_WASI_THREAD_STACK_MIN     (128 * 1024)

size_t orxWasiThreadStack(void)
{
    static size_t size = 0;
    if (size == 0)
    {
        size_t s = ORX_WASI_THREAD_STACK_DEFAULT;
        const char *e = getenv("REXXJVM_THREADSTACK");
        if (e != NULL && *e != '\0')
        {
            char *end;
            unsigned long v = strtoul(e, &end, 10);
            if (*end == 'k' || *end == 'K')
            {
                v *= 1024; end++;
            }
            else if (*end == 'm' || *end == 'M')
            {
                v *= 1024 * 1024; end++;
            }
            if (*end == '\0' && v > 0 && v <= 256UL * 1024 * 1024)
            {
                s = v < ORX_WASI_THREAD_STACK_MIN ? ORX_WASI_THREAD_STACK_MIN : (size_t)v;
            }
        }
        size = (s + 15) & ~(size_t)15;
    }
    return size;
}

/* platform/hosted's hooks (SysWasmHost.hpp): the stack of a thread the interpreter
   creates, whatever it asks for, and the start of the host's signals */
size_t orxWasmThreadStackSize(size_t requested)
{
    (void)requested;
    return orxWasiThreadStack();
}

void orxWasmStartSignals(void)
{
    orxWasiStartSignals();
}

/* Whether the Java stack of the thread that runs this code is running low
   (SysWasmHost.hpp): Endive's frames live there, so a deep nesting would end in
   the JVM's StackOverflowError; the interpreter asks this every few levels and
   raises Error 11 instead (host/.../StackProbe.java). */
RXJ_IMPORT(stack_low)
int rxj_stack_low(void);

int orxWasmNativeStackLow(void)
{
    return rxj_stack_low();
}

} // extern "C"
