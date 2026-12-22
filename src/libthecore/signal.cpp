#include "stdafx.h"

#ifdef M2_OS_WINDOWS
void signal_setup() {}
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
