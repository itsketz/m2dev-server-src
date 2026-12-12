#include "stdafx.h"
#include "Lock.h"

CLock::CLock()
{
}

CLock::~CLock()
{
}

void CLock::Initialize()
{
	m_bLocked = false;
#ifndef OS_WINDOWS
	pthread_mutex_init(&m_lock, NULL);
#else
	::InitializeCriticalSection(&m_lock);
#endif
}

void CLock::Destroy()
{
	assert(!m_bLocked && "lock didn't released");
#ifndef OS_WINDOWS
	pthread_mutex_destroy(&m_lock);
#else
	::DeleteCriticalSection(&m_lock);
#endif
}

void CLock::Lock()
{
#ifndef OS_WINDOWS
	pthread_mutex_lock(&m_lock);
#else
	::EnterCriticalSection(&m_lock);
#endif
	m_bLocked = true;
}
