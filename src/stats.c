#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>

long now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000000L + ts.tv_nsec;
}

void sleep_us(long us)
{
    struct timespec ts;

    ts.tv_sec = us / 1000000;
    ts.tv_nsec = (us % 1000000) * 1000;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
}

const char *mode_name(int mode)
{
    static const char *names[MODE_COUNT] = { "nosync", "sem_fifo", "sem", "monitor", "tower" };

    if (mode < 0 || mode >= MODE_COUNT)
        return "?";
    return names[mode];
}

void pname(char *buf, int id, int land)
{
    if (id < land)
        snprintf(buf, 16, "L%d", id);
    else
        snprintf(buf, 16, "T%d", id - land);
}

void vlog(const char *fmt, ...)
{
    char buf[256];
    int n, m;
    ssize_t w;
    va_list ap;

    if (sh == NULL || !sh->cfg.verbose)
        return;
    n = snprintf(buf, sizeof buf, "[%9.3f ms] ", (now_ns() - sh->cfg.start_ns) / 1e6);
    va_start(ap, fmt);
    m = vsnprintf(buf + n, sizeof buf - n, fmt, ap);
    va_end(ap);
    if (m < 0)
        return;
    n += m;
    if (n > (int)sizeof buf - 1)
        n = (int)sizeof buf - 1;
    w = write(STDOUT_FILENO, buf, n);
    (void)w;
}

static void stat_lock(void)
{
    while (sem_wait(&sh->stat_mutex) == -1 && errno == EINTR) {
    }
}

static void stat_unlock(void)
{
    sem_post(&sh->stat_mutex);
}

void audit_enter(int r)
{
    stat_lock();
    sh->on[r]++;
    sh->on_total++;
    sh->uses[r]++;
    if (sh->on[r] > 1)
        sh->collisions++;
    if (sh->on_total > sh->cfg.runways)
        sh->max_r_viol++;
    stat_unlock();
}

void audit_leave(int r)
{
    stat_lock();
    sh->on[r]--;
    sh->on_total--;
    stat_unlock();
}

void obs_land_waiting(int delta)
{
    stat_lock();
    sh->land_waiting_obs += delta;
    stat_unlock();
}

void obs_take_granted(void)
{
    stat_lock();
    if (sh->land_waiting_obs > 0)
        sh->prio_obs++;
    stat_unlock();
}

void record_op(int plane, int cls, int r, long t_req, long t_grant, long use_ns)
{
    long w = t_grant - t_req;

    stat_lock();
    sh->ops_done[cls]++;
    sh->wait_sum_ns[cls] += w;
    if (w > sh->wait_max_ns[cls])
        sh->wait_max_ns[cls] = w;
    sh->use_sum_ns += use_ns;
    if (cls == LAND && w > sh->cfg.fuel_ms * 1000000L)
        sh->fuel_emerg++;
    if (sh->nrecs < MAX_RECS) {
        oprec_t *o = &sh->recs[sh->nrecs++];
        o->plane = plane;
        o->cls = cls;
        o->runway = r;
        o->req_ns = t_req;
        o->grant_ns = t_grant;
    }
    stat_unlock();
}

void add_finish(long planned, long semops)
{
    stat_lock();
    sh->planned += planned;
    sh->sem_ops += semops;
    stat_unlock();
}

static void write_csv(const char *path, const char *mode, const outopt_t *o, double el,
                      long ops, double thr, double avg, double mx, long viol,
                      const shared_t *s, double wl, double wt, double mxl, double mxt,
                      double util, double spo)
{
    FILE *f = fopen(path, "a");

    if (f == NULL) {
        perror(path);
        return;
    }
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fprintf(f, "group,experiment,mode,param_name,param_value,run,elapsed_s,ops,"
                   "throughput_ops_s,avg_wait_ms,max_wait_ms,violations,"
                   "collisions,fuel_emergencies,wait_land_ms,wait_take_ms,max_wait_take_ms,"
                   "max_wait_land_ms,utilisation_pct,sem_ops_per_op,bonus_grants,"
                   "runways,land,takeoff\n");
    fprintf(f, "G2,%s,%s,%s,%s,%d,%.4f,%ld,%.2f,%.4f,%.4f,%ld,"
               "%ld,%ld,%.4f,%.4f,%.4f,%.4f,%.2f,%.2f,%ld,%d,%d,%d\n",
            o->experiment, mode, o->param_name, o->param_value, o->run, el, ops,
            thr, avg, mx, viol,
            s->collisions, s->fuel_emerg, wl, wt, mxt, mxl, util, spo, s->bonus_grants,
            s->cfg.runways, s->cfg.land, s->cfg.takeoff);
    fclose(f);
}

static void write_trace(const char *path, const shared_t *s)
{
    FILE *f = fopen(path, "w");
    long i;
    char name[16];

    if (f == NULL) {
        perror(path);
        return;
    }
    fprintf(f, "plane,class,runway,request_ms,grant_ms,wait_ms\n");
    for (i = 0; i < s->nrecs; i++) {
        const oprec_t *r = &s->recs[i];
        pname(name, r->plane, s->cfg.land);
        fprintf(f, "%s,%s,%d,%.3f,%.3f,%.3f\n", name, r->cls == LAND ? "land" : "takeoff",
                r->runway, (r->req_ns - s->cfg.start_ns) / 1e6,
                (r->grant_ns - s->cfg.start_ns) / 1e6, (r->grant_ns - r->req_ns) / 1e6);
    }
    fclose(f);
}

long stats_report(const shared_t *s, long elapsed_ns, int children_ok, int ipc_clean,
                  const outopt_t *o)
{
    const config_t *c = &s->cfg;
    long nl = s->ops_done[LAND];
    long nt = s->ops_done[TAKE];
    long ops = nl + nt;
    long expected = c->deadline_ns > 0 ? s->planned : (long)(c->land + c->takeoff) * c->ops;
    double el = elapsed_ns / 1e9;
    double thr = el > 0 ? ops / el : 0;
    double wl = nl ? s->wait_sum_ns[LAND] / 1e6 / nl : 0;
    double wt = nt ? s->wait_sum_ns[TAKE] / 1e6 / nt : 0;
    double avg = ops ? (s->wait_sum_ns[LAND] + s->wait_sum_ns[TAKE]) / 1e6 / ops : 0;
    double mxl = s->wait_max_ns[LAND] / 1e6;
    double mxt = s->wait_max_ns[TAKE] / 1e6;
    double mx = mxl > mxt ? mxl : mxt;
    double util = el > 0 ? 100.0 * s->use_sum_ns / ((double)elapsed_ns * c->runways) : 0;
    double spo = ops ? (double)s->sem_ops / ops : 0;
    int prio_mode = c->mode == MODE_SEM || c->mode == MODE_MONITOR || c->mode == MODE_TOWER;
    int done_ok = ops == expected && children_ok;
    long viol;
    char mode[32];
    int r;

    snprintf(mode, sizeof mode, "%s%s", mode_name(c->mode),
             c->mode == MODE_TOWER && c->bonus_k > 0 ? "_bonus" : "");
    viol = s->collisions + s->max_r_viol + (prio_mode ? s->prio_viol : 0) + !done_ok + !ipc_clean;

    printf("\n=== Summary: mode=%s R=%d L=%d T=%d seed=%ld ===\n", mode, c->runways, c->land,
           c->takeoff, c->seed);
    printf("elapsed time       : %.3f s\n", el);
    printf("operations         : %ld landings, %ld take-offs, %ld total\n", nl, nt, ops);
    printf("throughput         : %.1f ops/s\n", thr);
    printf("wait landing       : avg %.3f ms, max %.3f ms\n", wl, mxl);
    printf("wait take-off      : avg %.3f ms, max %.3f ms\n", wt, mxt);
    printf("wait all           : avg %.3f ms, max %.3f ms\n", avg, mx);
    printf("runway utilisation : %.1f %%\n", util);
    for (r = 0; r < c->runways; r++)
        printf("runway %-2d used    : %ld times\n", r, s->uses[r]);
    printf("fuel emergencies   : %ld (landing waited more than %ld ms)\n", s->fuel_emerg, c->fuel_ms);
    printf("sem ops per op     : %.2f\n", spo);
    if (c->mode == MODE_TOWER && c->bonus_k > 0)
        printf("bonus take-offs    : %ld (K=%d)\n", s->bonus_grants, c->bonus_k);
    printf("\n");

    if (s->collisions == 0)
        printf("CHECK one_per_runway: PASS\n");
    else
        printf("CHECK one_per_runway: FAIL (%ld collisions: two planes on one runway)\n",
               s->collisions);

    if (s->max_r_viol == 0)
        printf("CHECK max_R: PASS\n");
    else
        printf("CHECK max_R: FAIL (%ld grants with more than %d planes on runways)\n",
               s->max_r_viol, c->runways);

    if (done_ok)
        printf("CHECK all_done: PASS (%ld of %ld)\n", ops, expected);
    else
        printf("CHECK all_done: FAIL (%ld of %ld completed%s)\n", ops, expected,
               children_ok ? "" : ", a child process failed");

    if (!prio_mode)
        printf("CHECK priority: PASS (not a priority mode; %ld take-offs passed a waiting landing)\n",
               s->prio_obs);
    else if (s->prio_viol == 0)
        printf("CHECK priority: PASS\n");
    else
        printf("CHECK priority: FAIL (%ld take-offs granted while a landing waited)\n",
               s->prio_viol);

    if (ipc_clean)
        printf("CHECK ipc_clean: PASS\n");
    else
        printf("CHECK ipc_clean: FAIL (%s or %s still exists)\n", SHM_NAME, MQ_NAME);

    if (o->csv != NULL)
        write_csv(o->csv, mode, o, el, ops, thr, avg, mx, viol, s, wl, wt, mxl, mxt, util, spo);
    if (o->trace != NULL)
        write_trace(o->trace, s);
    return viol;
}
