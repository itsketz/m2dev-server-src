#include "stdafx.h"

#include <atomic>

#ifndef M2_OS_WINDOWS
#include <sys/socket.h>
#endif

// [5c-13] see wakeup.h

static socket_t s_wakeRead = INVALID_SOCKET;
static socket_t s_wakeWrite = INVALID_SOCKET;
static std::atomic<bool> s_bWakePending{false};

#ifdef M2_OS_WINDOWS
// Windows has no socketpair: connect two TCP sockets over the loopback interface. The listener
// accepts exactly one connection and is closed at once; the accepted peer must be our own client
// socket (port check), otherwise another local process connected first and the pair is refused.
static bool wakeup_make_pair(socket_t& rRead, socket_t& rWrite)
{
	socket_t sListen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (sListen == INVALID_SOCKET)
		return false;

	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sa.sin_port = 0;	// any free port

	int iLen = sizeof(sa);

	if (bind(sListen, (struct sockaddr*) &sa, sizeof(sa)) != 0 ||
		listen(sListen, 1) != 0 ||
		getsockname(sListen, (struct sockaddr*) &sa, &iLen) != 0)
	{
		closesocket(sListen);
		return false;
	}

	socket_t sClient = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (sClient == INVALID_SOCKET || connect(sClient, (struct sockaddr*) &sa, sizeof(sa)) != 0)
	{
		if (sClient != INVALID_SOCKET)
			closesocket(sClient);
		closesocket(sListen);
		return false;
	}

	struct sockaddr_in saPeer, saClient;
	int iPeerLen = sizeof(saPeer), iClientLen = sizeof(saClient);
	socket_t sServer = accept(sListen, (struct sockaddr*) &saPeer, &iPeerLen);
	closesocket(sListen);

	if (sServer == INVALID_SOCKET ||
		getsockname(sClient, (struct sockaddr*) &saClient, &iClientLen) != 0 ||
		saPeer.sin_port != saClient.sin_port || saPeer.sin_addr.s_addr != saClient.sin_addr.s_addr)
	{
		if (sServer != INVALID_SOCKET)
			closesocket(sServer);
		closesocket(sClient);
		return false;
	}

	socket_nodelay(sClient);	// one byte at a time: no Nagle delay behind a delayed ACK
	rRead = sServer;
	rWrite = sClient;
	return true;
}
#else
static bool wakeup_make_pair(socket_t& rRead, socket_t& rWrite)
{
	int fds[2];

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0)
		return false;

	rRead = fds[0];
	rWrite = fds[1];
	return true;
}
#endif

bool thecore_wakeup_init(void)
{
	if (s_wakeRead != INVALID_SOCKET)
		return true;

	socket_t sRead, sWrite;

	if (!wakeup_make_pair(sRead, sWrite))
	{
#ifdef M2_OS_WINDOWS
		sys_err("wakeup: socket pair failed (WSA error %d)", WSAGetLastError());
#else
		sys_err("wakeup: socket pair failed: %s", strerror(errno));
#endif
		return false;
	}

	socket_nonblock(sRead);
	socket_nonblock(sWrite);	// never block a SQL thread (the byte is only a hint)
	socket_cloexec(sRead);	// [4b-12]
	socket_cloexec(sWrite);
	s_wakeRead = sRead;
	s_wakeWrite = sWrite;
	s_bWakePending.store(false);
	return true;
}

void thecore_wakeup_destroy(void)
{
	if (s_wakeRead == INVALID_SOCKET)
		return;

	socket_close(s_wakeRead);
	socket_close(s_wakeWrite);
	s_wakeRead = INVALID_SOCKET;
	s_wakeWrite = INVALID_SOCKET;
}

socket_t thecore_wakeup_fd(void)
{
	return s_wakeRead;
}

void thecore_wakeup_signal(void)
{
	// Only the first signal since the last consume writes: the main loop reads all results anyway.
	if (s_bWakePending.exchange(true, std::memory_order_acq_rel))
		return;

	if (s_wakeWrite == INVALID_SOCKET)
		return;

	const char c = 1;
#if defined(M2_OS_WINDOWS)
	send(s_wakeWrite, &c, 1, 0);
#elif defined(MSG_NOSIGNAL)
	send(s_wakeWrite, &c, 1, MSG_NOSIGNAL);
#else
	send(s_wakeWrite, &c, 1, 0);	// SIGPIPE is ignored (signal_setup)
#endif
	// A failed send (would block) is harmless: then bytes are still unread and wake the loop.
}

bool thecore_wakeup_consume(void)
{
	if (s_wakeRead == INVALID_SOCKET)
		return false;

	// Drain first, then re-arm. A signal before the re-arm sees "pending" and writes nothing - its
	// result is read by the caller, who pops the result queues after this call. A signal after the
	// re-arm writes a new byte (next wake-up). The other order could swallow the byte of a signal
	// that came between re-arm and drain and leave "pending" set without a byte: no more wake-ups.
	char buf[64];

	while (recv(s_wakeRead, buf, sizeof(buf), 0) > 0)
		;

	const bool bWasPending = s_bWakePending.exchange(false, std::memory_order_acq_rel);

	return bWasPending;
}
