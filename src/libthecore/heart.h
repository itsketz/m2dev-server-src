#pragma once
typedef struct heart	HEART;
typedef struct heart *	LPHEART;

typedef void (*HEARTFUNC) (LPHEART heart, int pulse);

// [5c-05] Wait function for the time until the next pulse: waits at most *timeout for network
// events and processes them (game: io_loop, db: CClientManager::ProcessIO). Returns false on a
// fatal error (the wait for this pulse ends). Without one, heart_idle sleeps as before.
typedef bool (*HEARTWAITFUNC) (struct timeval * timeout);

struct heart
{
    HEARTFUNC		func;

    struct timeval	before_sleep;
    struct timeval	opt_time;
    struct timeval	last_time;

    int			passes_per_sec;
    int			pulse;

    HEARTWAITFUNC	wait_func;	// [5c-05] NULL = thecore_sleep
};

LPHEART	heart_new(int opt_usec, HEARTFUNC func);
int	    heart_idle(LPHEART ht);	// 몇 pulse가 지났나 리턴한다.
void	heart_beat(LPHEART ht, int pulses);
void	heart_set_wait_func(LPHEART ht, HEARTWAITFUNC func);	// [5c-05]
