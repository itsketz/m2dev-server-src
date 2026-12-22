#include "stdafx.h"

extern volatile int num_events_called;

LPHEART heart_new(int opt_usec, HEARTFUNC func)
{
    LPHEART ht;

    if (!func)
    {
        sys_err("no function defined");
        return NULL;
    }

    CREATE(ht, HEART, 1);

    ht->func = func;
    ht->wait_func = NULL;
    ht->opt_time.tv_sec = 0;
    ht->opt_time.tv_usec = opt_usec;
    ht->passes_per_sec = 1000000 / opt_usec;
    gettimeofday(&ht->last_time, (struct timezone*)0);
    gettimeofday(&ht->before_sleep, (struct timezone*)0);
    return (ht);
}

int heart_idle(LPHEART ht)
{
    struct timeval now, process_time, timeout, temp_time;
    int missed_pulse;

    gettimeofday(&ht->before_sleep, (struct timezone*)0);
    process_time = *timediff(&ht->before_sleep, &ht->last_time);

    /*
     * If we were asleep for more than one pass, count missed pulses and sleep
     * until we're resynchronized with the next upcoming pulse.
     */
    if (process_time.tv_sec == 0 && process_time.tv_usec < ht->opt_time.tv_usec)
    {
        missed_pulse = 0;
    }
    else
    {
        missed_pulse = process_time.tv_sec * ht->passes_per_sec;
        missed_pulse += process_time.tv_usec / ht->opt_time.tv_usec;
    }

    if (missed_pulse > 0)
    {
        gettimeofday(&ht->last_time, (struct timezone*)0);
    }
    else
    {
        /* Calculate the time we should wake up */
        temp_time = *timediff(&ht->opt_time, &process_time);
        ht->last_time = *timeadd(&ht->before_sleep, &temp_time);

        /* Now keep sleeping until that time has come */
        gettimeofday(&now, (struct timezone*)0);
        timeout = *timediff(&ht->last_time, &now);

        if (!ht->wait_func)
            thecore_sleep(&timeout);
        else
        {
            // [5c-05] Instead of sleeping until the next pulse: wait for network events and
            // process them right away, until the pulse is due. The pulse arithmetic above and
            // below is unchanged (same last_time, same number of pulses per second); only the
            // network input/output is handled earlier. Signals (EINTR) and shutdown end the
            // wait early, as they ended thecore_sleep (select) before.
            while (timeout.tv_sec > 0 || timeout.tv_usec > 0)
            {
                if (!ht->wait_func(&timeout))
                {
                    // error in the wait function: sleep the rest as before (no busy loop, pulse on time)
                    gettimeofday(&now, (struct timezone*)0);
                    timeout = *timediff(&ht->last_time, &now);
                    thecore_sleep(&timeout);
                    break;
                }

                if (thecore_is_shutdowned())
                    break;

                gettimeofday(&now, (struct timezone*)0);
                timeout = *timediff(&ht->last_time, &now);
            }
        }
    }

    ++missed_pulse;

    if (missed_pulse <= 0)
    {
        sys_err("missed_pulse is not positive! (%d)", missed_pulse);
        missed_pulse = 1;
    }

    if (missed_pulse > (30 * ht->passes_per_sec))
    {
        sys_err("losing %d seconds. (lag occured)", missed_pulse / ht->passes_per_sec);
        missed_pulse = 30 * ht->passes_per_sec;
    }

    return missed_pulse;
}

void heart_set_wait_func(LPHEART ht, HEARTWAITFUNC func)
{
    ht->wait_func = func;
}
