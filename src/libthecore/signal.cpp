#include "stdafx.h"

#ifdef M2_OS_WINDOWS
// [4c-11] Orderly shutdown on Windows, the counterpart of SIGTERM/SIGINT/SIGHUP (hupsig) on Unix.
// Windows calls the console control handler in a thread of its own: it only sets `shutdowned`
// (atomic), the main loop then ends at the next pulse and runs the normal shutdown (cores: save
// all players, flush; db: flush the caches). Before, there was no handler: Ctrl+C / Ctrl+Break /
// closing the console window ended the process at once (default handler = ExitProcess), and
// stop.py used taskkill /F.
//   CTRL_C_EVENT, CTRL_BREAK_EVENT: return TRUE = handled, the process keeps running until the
//     main loop has finished. stop.py sends CTRL_BREAK_EVENT to the process group (start.py starts
//     every process with CREATE_NEW_PROCESS_GROUP, in such a group Ctrl+C is ignored by Windows).
//   CTRL_CLOSE_EVENT (console window closed), CTRL_SHUTDOWN_EVENT (system shutdown): Windows ends
//     the process as soon as the handler returns, and at the latest after a system timeout
//     (about 5 s for CTRL_CLOSE_EVENT). The handler therefore does not return: it waits while the
//     main thread shuts down; the process ends when main() returns (or at the system timeout).
//   CTRL_LOGOFF_EVENT: not handled (default behaviour as before) - it is sent for the log-off of
//     any user, a server running as a service must not stop because of it.
static void signal_console_msg(const char* msg)
{
    // only the C runtime here (no sys_log: the handler runs in a foreign thread)
    fputs(msg, stderr);
    fflush(stderr);
}

static BOOL WINAPI signal_console_handler(DWORD dwCtrlType)
{
    switch (dwCtrlType)
    {
	case CTRL_C_EVENT:
	case CTRL_BREAK_EVENT:
	    shutdowned = TRUE;
	    signal_console_msg("CTRL_C/CTRL_BREAK has been received. shutting down.\n");
	    return TRUE;

	case CTRL_CLOSE_EVENT:
	case CTRL_SHUTDOWN_EVENT:
	    shutdowned = TRUE;
	    signal_console_msg("CTRL_CLOSE/CTRL_SHUTDOWN has been received. shutting down.\n");
	    for (;;)
		Sleep(1000);	// ended by ExitProcess at the end of main() or by the system timeout

	default:
	    return FALSE;
    }
}

void signal_setup()
{
    if (!SetConsoleCtrlHandler(signal_console_handler, TRUE))
	sys_err("SetConsoleCtrlHandler failed (error %lu): no orderly shutdown on Ctrl+Break", (unsigned long) GetLastError());
}

void signal_timer_disable() {}
void signal_timer_enable(int timeout_seconds) {}
#else
#define RETSIGTYPE void

// Signal handlers may only call async-signal-safe functions. sys_err/sys_log take
// locks and allocate (spdlog): a signal arriving while the main thread logs can
// deadlock the process. write(2) is async-signal-safe.
static void signal_safe_err(const char* msg)
{
    ssize_t r = write(STDERR_FILENO, msg, strlen(msg));
    (void) r;
}

RETSIGTYPE reap(int sig)
{
    while (waitpid(-1, NULL, WNOHANG) > 0);
    signal(SIGCHLD, reap);
}


RETSIGTYPE checkpointing(int sig)
{
    if (!tics.load())
    {
        signal_safe_err("CHECKPOINT shutdown: tics did not updated.\n");
        abort();
    }
    else
	    tics.store(0);
}


RETSIGTYPE hupsig(int sig)
{
    shutdowned = TRUE;
    signal_safe_err("SIGHUP, SIGINT, SIGTERM signal has been received. shutting down.\n");
}

RETSIGTYPE usrsig(int sig)
{
    core_dump();
}

void signal_timer_disable(void)
{
    struct itimerval itime;
    struct timeval interval;

    interval.tv_sec	= 0;
    interval.tv_usec	= 0;

    itime.it_interval = interval;
    itime.it_value = interval;

    setitimer(ITIMER_VIRTUAL, &itime, NULL);
}

void signal_timer_enable(int sec)
{
    struct itimerval itime;
    struct timeval interval;

    interval.tv_sec	= sec;
    interval.tv_usec	= 0;

    itime.it_interval = interval;
    itime.it_value = interval;

    setitimer(ITIMER_VIRTUAL, &itime, NULL);
}

void signal_setup(void)
{
    signal_timer_enable(30);

    signal(SIGVTALRM, checkpointing);

    /* just to be on the safe side: */
    signal(SIGHUP, hupsig);
    signal(SIGCHLD, reap);
    signal(SIGINT, hupsig);
    signal(SIGTERM, hupsig);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGALRM, SIG_IGN);
    signal(SIGUSR1, usrsig);
}

#endif
