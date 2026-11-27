#include "common.h"
#include <stdio.h>
#include <stdlib.h>

static void init_sem(sem_t *s, unsigned value)
{
    if (sem_init(s, 1, value) == -1) {
        perror("sem_init");
        exit(1);
    }
}

void mon_init(monitor_t *m)
{
    init_sem(&m->mutex, 1);
    init_sem(&m->next, 0);
    m->next_count = 0;
}

void mon_enter(monitor_t *m)
{
    P(&m->mutex);
}

void mon_leave(monitor_t *m)
{
    if (m->next_count > 0)
        V(&m->next);
    else
        V(&m->mutex);
}

void cond_init(cond_t *c)
{
    init_sem(&c->sem, 0);
    c->count = 0;
}

void cond_wait(monitor_t *m, cond_t *c)
{
    c->count++;
    if (m->next_count > 0)
        V(&m->next);
    else
        V(&m->mutex);
    P(&c->sem);
    c->count--;
}

void cond_signal(monitor_t *m, cond_t *c)
{
    if (c->count > 0) {
        m->next_count++;
        V(&c->sem);
        P(&m->next);
        m->next_count--;
    }
}
