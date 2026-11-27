#ifndef COMMON_H
#define COMMON_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stddef.h>
#include <semaphore.h>
#include <mqueue.h>
#include "monitor.h"

#define SHM_NAME "/cse325_g2_shm"
#define MQ_NAME  "/cse325_g2_req"

#define MAX_PLANES  64
#define MAX_RUNWAYS 16
#define MAX_RECS    200000

#define LAND 0
#define TAKE 1

#define LAND_USE_MS 3
#define TAKE_USE_MS 2
#define MAX_PREP_US 5000

enum { MODE_NOSYNC, MODE_SEM_FIFO, MODE_SEM, MODE_MONITOR, MODE_TOWER, MODE_COUNT };

enum { MSG_LAND_REQ = 1, MSG_TAKE_REQ, MSG_RELEASE, MSG_DONE };

struct msg {
    int type;
    int plane;
    long t_ns;
};

typedef struct {
    int plane;
    int cls;
    int runway;
    long req_ns;
    long grant_ns;
} oprec_t;

typedef struct {
    int plane[MAX_PLANES];
    long t_ns[MAX_PLANES];
    int head;
    int len;
} pqueue_t;

typedef struct {
    int mode;
    int runways;
    int land;
    int takeoff;
    int verbose;
    int bonus_k;
    long ops;
    long fuel_ms;
    long seed;
    long start_ns;
    long deadline_ns;
} config_t;

typedef struct {
    const char *csv;
    const char *trace;
    const char *experiment;
    const char *param_name;
    const char *param_value;
    int run;
} outopt_t;

typedef struct {
    config_t cfg;

    int occupant[MAX_RUNWAYS];
    long uses[MAX_RUNWAYS];

    sem_t stat_mutex;
    int on[MAX_RUNWAYS];
    int on_total;
    long collisions;
    long max_r_viol;
    long prio_viol;
    long prio_obs;
    long land_waiting_obs;
    long bonus_grants;
    long ops_done[2];
    long wait_sum_ns[2];
    long wait_max_ns[2];
    long use_sum_ns;
    long fuel_emerg;
    long sem_ops;
    long planned;
    long nrecs;
    oprec_t recs[MAX_RECS];

    sem_t runways;
    sem_t table_mutex;

    sem_t mutex;
    sem_t land_gate;
    sem_t take_gate;
    int free_rw;
    int wait_land;
    int wait_take;

    monitor_t mon;
    cond_t land_ok;
    cond_t take_ok;
    int m_free;
    int m_wait_land;

    monitor_t tmon;
    pqueue_t landq;
    pqueue_t takeq;
    int t_free;
    int consec_land;
    sem_t grant[MAX_PLANES];
    int grant_runway[MAX_PLANES];
} shared_t;

extern shared_t *sh;
extern mqd_t g_mq;
extern long local_semops;

void P(sem_t *s);
void V(sem_t *s);
int ipc_create(const config_t *cfg);
void ipc_destroy(void);
int ipc_is_clean(void);
int runway_take(int id);

long now_ns(void);
void sleep_us(long us);
const char *mode_name(int mode);
void pname(char *buf, int id, int land);
void vlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void audit_enter(int r);
void audit_leave(int r);
void obs_land_waiting(int delta);
void obs_take_granted(void);
void record_op(int plane, int cls, int r, long t_req, long t_grant, long use_ns);
void add_finish(long planned, long semops);
long stats_report(const shared_t *s, long elapsed_ns, int children_ok, int ipc_clean,
                  const outopt_t *o);

void plane_run(int id, int cls);
void tower_run(void);

#endif
