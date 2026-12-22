#pragma once

#include <atomic>

extern std::atomic<int> tics;
extern std::atomic<int> shutdowned;

#include "heart.h"

extern LPHEART	thecore_heart;


int			thecore_init(int fps, HEARTFUNC heartbeat_func);
int			thecore_idle(void);
void		thecore_shutdown(void);
void		thecore_destroy(void);
int			thecore_pulse(void);
int			thecore_is_shutdowned(void);

void		thecore_tick(void); // tics 증가

