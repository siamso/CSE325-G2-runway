#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

static int acquire_nosync(int id)
{
    int r = id % sh->cfg.runways;
    sh->occupant[r] = id;
    return r;
}

static void release_nosync(int r)
{
    sh->occupant[r] = -1;
}

static int acquire_fifo(int id)
{
    int r;

    P(&sh->runways);
    P(&sh->table_mutex);
    r = runway_take(id);
    V(&sh->table_mutex);
    return r;
}

static void release_fifo(int r)
{
    P(&sh->table_mutex);
    sh->occupant[r] = -1;
    V(&sh->table_mutex);
    V(&sh->runways);
}

static int acquire_sem(int id, int cls)
{
    int r;

    P(&sh->mutex);
    if (sh->free_rw > 0) {
        if (cls == TAKE && sh->wait_land > 0)
            sh->prio_viol++;
        sh->free_rw--;
        V(&sh->mutex);
    } else if (cls == LAND) {
        sh->wait_land++;
        V(&sh->mutex);
        P(&sh->land_gate);
    } else {
        sh->wait_take++;
        V(&sh->mutex);
        P(&sh->take_gate);
    }
    P(&sh->table_mutex);
    r = runway_take(id);
    V(&sh->table_mutex);
    return r;
}

static void release_sem(int r)
{
    P(&sh->table_mutex);
    sh->occupant[r] = -1;
    V(&sh->table_mutex);

    P(&sh->mutex);
    if (sh->wait_land > 0) {
        sh->wait_land--;
        V(&sh->land_gate);
    } else if (sh->wait_take > 0) {
        sh->wait_take--;
        V(&sh->take_gate);
    } else {
        sh->free_rw++;
    }
    V(&sh->mutex);
}

static int request_land(int id)
{
    int r;

    mon_enter(&sh->mon);
    if (sh->m_free == 0) {
        sh->m_wait_land++;
        cond_wait(&sh->mon, &sh->land_ok);
        sh->m_wait_land--;
    }
    sh->m_free--;
    r = runway_take(id);
    mon_leave(&sh->mon);
    return r;
}

static int request_takeoff(int id)
{
    int r;

    mon_enter(&sh->mon);
    if (sh->m_free == 0 || sh->m_wait_land > 0)
        cond_wait(&sh->mon, &sh->take_ok);
    if (sh->m_wait_land > 0)
        sh->prio_viol++;
    sh->m_free--;
    r = runway_take(id);
    mon_leave(&sh->mon);
    return r;
}

static void release(int r)
{
    mon_enter(&sh->mon);
    sh->occupant[r] = -1;
    sh->m_free++;
    if (sh->m_wait_land > 0)
        cond_signal(&sh->mon, &sh->land_ok);
    else
        cond_signal(&sh->mon, &sh->take_ok);
    mon_leave(&sh->mon);
}

static void send_msg(int type, int id)
{
    struct msg m = { type, id, now_ns() };

    while (mq_send(g_mq, (const char *)&m, sizeof m, 0) == -1) {
        if (errno != EINTR) {
            perror("mq_send");
            exit(1);
        }
    }
}

static int acquire_tower(int id, int cls)
{
    send_msg(cls == LAND ? MSG_LAND_REQ : MSG_TAKE_REQ, id);
    P(&sh->grant[id]);
    return sh->grant_runway[id];
}

static void release_tower(int id)
{
    send_msg(MSG_RELEASE, id);
}

static int do_acquire(int id, int cls)
{
    switch (sh->cfg.mode) {
    case MODE_NOSYNC:   return acquire_nosync(id);
    case MODE_SEM_FIFO: return acquire_fifo(id);
    case MODE_SEM:      return acquire_sem(id, cls);
    case MODE_MONITOR:  return cls == LAND ? request_land(id) : request_takeoff(id);
    default:            return acquire_tower(id, cls);
    }
}

static void do_release(int id, int r)
{
    switch (sh->cfg.mode) {
    case MODE_NOSYNC:   release_nosync(r); break;
    case MODE_SEM_FIFO: release_fifo(r); break;
    case MODE_SEM:      release_sem(r); break;
    case MODE_MONITOR:  release(r); break;
    default:            release_tower(id); break;
    }
}

void plane_run(int id, int cls)
{
    const config_t *c = &sh->cfg;
    unsigned seed = (unsigned)(c->seed * 1000 + id);
    long use_us = (cls == LAND ? LAND_USE_MS : TAKE_USE_MS) * 1000L;
    int observe = c->mode == MODE_NOSYNC || c->mode == MODE_SEM_FIFO;
    int tower = c->mode == MODE_TOWER;
    long done = 0;
    char name[16];

    pname(name, id, c->land);

    while (c->deadline_ns > 0 ? now_ns() < c->deadline_ns : done < c->ops) {
        long t_req, t_grant, t_rel;
        int r;

        sleep_us(rand_r(&seed) % (MAX_PREP_US + 1));
        vlog("%s requests %s\n", name, cls == LAND ? "landing" : "take-off");

        if (observe && cls == LAND)
            obs_land_waiting(1);
        t_req = now_ns();
        r = do_acquire(id, cls);
        t_grant = now_ns();
        if (observe) {
            if (cls == LAND)
                obs_land_waiting(-1);
            else
                obs_take_granted();
        }

        if (!tower)
            audit_enter(r);
        vlog("%s granted runway %d (waited %.3f ms)\n", name, r, (t_grant - t_req) / 1e6);
        sleep_us(use_us);
        if (!tower)
            audit_leave(r);

        t_rel = now_ns();
        do_release(id, r);
        vlog("%s released runway %d\n", name, r);
        record_op(id, cls, r, t_req, t_grant, t_rel - t_grant);
        done++;
    }

    if (tower)
        send_msg(MSG_DONE, id);
    add_finish(done, local_semops);
}


  
