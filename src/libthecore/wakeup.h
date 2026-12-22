#pragma once

// [5c-13] Wake-up of the main loop from other threads (SQL threads), portable for the fdwatch
// backends kqueue (FreeBSD) and select (Linux, Windows).
//
// A connected socket pair: the read end is watched by the main loop's fdwatch (FDW_READ, client
// data NULL), the write end gets one byte when a thread signals. Unix: socketpair(AF_UNIX);
// Windows (select only works with sockets): two TCP sockets connected over 127.0.0.1, the listener
// is closed right after the connection is made.
//
// Signals are coalesced: only the first signal after thecore_wakeup_consume() writes a byte, so the
// pair never fills up, however many results arrive.
//
// Threads: thecore_wakeup_init/consume/destroy only in the main thread. thecore_wakeup_signal from
// any thread, but only between init and destroy: callers publish the function through an atomic
// (CAsyncSQL::SetResultNotify) after init and the threads are joined before destroy.

bool		thecore_wakeup_init(void);		// false: no pair (feature off, error in syserr)
void		thecore_wakeup_destroy(void);
socket_t	thecore_wakeup_fd(void);		// read end, INVALID_SOCKET without init
void		thecore_wakeup_signal(void);	// any thread: wake the main loop (one byte, coalesced)
bool		thecore_wakeup_consume(void);	// main thread: read all bytes, re-arm; true = was signalled
