#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static void q_push(pqueue_t *q, int plane, long t_ns)
{
    int i = (q->head + q->len) % MAX_PLANES;

    q->plane[i] = plane;
    q->t_ns[i] = t_ns;
    q->len++;
}

static int q_pop(pqueue_t *q)
{
    int plane = q->plane[q->head];

    q->head = (q->head + 1) % MAX_PLANES;
    q->len--;
    return plane;
}

static int pick_next(void)
{
    pqueue_t *lq = &sh->landq;
    pqueue_t *tq = &sh->takeq;
    long half_fuel_ns = sh->cfg.fuel_ms * 1000000L / 2;

    if (lq->len > 0) {
        if (sh->cfg.bonus_k > 0 && sh->consec_land >= sh->cfg.bonus_k && tq->len > 0 &&
            now_ns() - lq->t_ns[lq->head] <= half_fuel_ns) {
            sh->bonus_grants++;
            sh->consec_land = 0;
            return q_pop(tq);
        }
        sh->consec_land++;
        return q_pop(lq);
    }
    if (tq->len > 0) {
        sh->consec_land = 0;
        return q_pop(tq);
    }
    return -1;
}

static int tw_request(int plane, int cls, long t_ns)
{
    int r = -1;

    mon_enter(&sh->tmon);
    if (sh->t_free > 0) {
        if (cls == TAKE && sh->landq.len > 0)
            sh->prio_viol++;
        sh->consec_land = cls == LAND ? sh->consec_land + 1 : 0;
        sh->t_free--;
        r = runway_take(plane);
    } else {
        q_push(cls == LAND ? &sh->landq : &sh->takeq, plane, t_ns);
    }
    mon_leave(&sh->tmon);
    return r;
}

static int tw_release(int plane, int *next)
{
    int r = -1;

    mon_enter(&sh->tmon);
    sh->occupant[sh->grant_runway[plane]] = -1;
    sh->t_free++;
    *next = pick_next();
    if (*next >= 0) {
        if (*next >= sh->cfg.land && sh->landq.len > 0 && sh->cfg.bonus_k == 0)
            sh->prio_viol++;
        sh->t_free--;
        r = runway_take(*next);
    }
    mon_leave(&sh->tmon);
    return r;
}

static void give(int plane, int r)
{
    char name[16];

    pname(name, plane, sh->cfg.land);
    sh->grant_runway[plane] = r;
    audit_enter(r);
    vlog("tower: runway %d -> %s\n", r, name);
    V(&sh->grant[plane]);
}

void tower_run(void)
{
    struct mq_attr attr;
    char *buf;
    int finished = 0;
    int planes = sh->cfg.land + sh->cfg.takeoff;

    if (mq_getattr(g_mq, &attr) == -1) {
        perror("mq_getattr");
        exit(1);
    }
    buf = malloc(attr.mq_msgsize);
    if (buf == NULL) {
        perror("malloc");
        exit(1);
    }
    vlog("tower: ready\n");

    while (finished < planes) {
        struct msg m;
        int r, next, old;

        if (mq_receive(g_mq, buf, attr.mq_msgsize, NULL) == -1) {
            if (errno == EINTR)
                continue;
            perror("mq_receive");
            exit(1);
        }
        memcpy(&m, buf, sizeof m);

        if (m.type == MSG_LAND_REQ || m.type == MSG_TAKE_REQ) {
            r = tw_request(m.plane, m.type == MSG_LAND_REQ ? LAND : TAKE, m.t_ns);
            if (r >= 0)
                give(m.plane, r);
        } else if (m.type == MSG_RELEASE) {
            old = sh->grant_runway[m.plane];
            r = tw_release(m.plane, &next);
            audit_leave(old);
            if (next >= 0)
                give(next, r);
        } else if (m.type == MSG_DONE) {
            finished++;
        }
    }

    free(buf);
    vlog("tower: all planes finished, exiting\n");
    add_finish(0, local_semops);
}
