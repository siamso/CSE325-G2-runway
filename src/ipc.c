#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

shared_t *sh = NULL;
mqd_t g_mq = (mqd_t)-1;
long local_semops = 0;

void P(sem_t *s)
{
    while (sem_wait(s) == -1) {
        if (errno != EINTR) {
            perror("sem_wait");
            exit(1);
        }
    }
    local_semops++;
}

void V(sem_t *s)
{
    if (sem_post(s) == -1) {
        perror("sem_post");
        exit(1);
    }
    local_semops++;
}

static void init_sem(sem_t *s, unsigned value)
{
    if (sem_init(s, 1, value) == -1) {
        perror("sem_init");
        exit(1);
    }
}

int ipc_create(const config_t *cfg)
{
    int fd, i;

    shm_unlink(SHM_NAME);
    fd = shm_open(SHM_NAME, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd == -1) {
        perror("shm_open");
        return -1;
    }
    if (ftruncate(fd, sizeof(shared_t)) == -1) {
        perror("ftruncate");
        close(fd);
        shm_unlink(SHM_NAME);
        return -1;
    }
    sh = mmap(NULL, sizeof(shared_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (sh == MAP_FAILED) {
        perror("mmap");
        sh = NULL;
        shm_unlink(SHM_NAME);
        return -1;
    }

    memset(sh, 0, sizeof(shared_t));
    sh->cfg = *cfg;
    for (i = 0; i < MAX_RUNWAYS; i++)
        sh->occupant[i] = -1;

    init_sem(&sh->stat_mutex, 1);

    init_sem(&sh->runways, cfg->runways);
    init_sem(&sh->table_mutex, 1);

    init_sem(&sh->mutex, 1);
    init_sem(&sh->land_gate, 0);
    init_sem(&sh->take_gate, 0);
    sh->free_rw = cfg->runways;

    mon_init(&sh->mon);
    cond_init(&sh->land_ok);
    cond_init(&sh->take_ok);
    sh->m_free = cfg->runways;

    mon_init(&sh->tmon);
    sh->t_free = cfg->runways;
    for (i = 0; i < MAX_PLANES; i++)
        init_sem(&sh->grant[i], 0);

    if (cfg->mode == MODE_TOWER) {
        struct mq_attr attr;
        memset(&attr, 0, sizeof attr);
        attr.mq_maxmsg = 10;
        attr.mq_msgsize = sizeof(struct msg);
        mq_unlink(MQ_NAME);
        g_mq = mq_open(MQ_NAME, O_CREAT | O_EXCL | O_RDWR, 0600, &attr);
        if (g_mq == (mqd_t)-1) {
            perror("mq_open");
            ipc_destroy();
            return -1;
        }
    }
    return 0;
}

void ipc_destroy(void)
{
    if (g_mq != (mqd_t)-1) {
        mq_close(g_mq);
        g_mq = (mqd_t)-1;
    }
    mq_unlink(MQ_NAME);
    if (sh != NULL) {
        munmap(sh, sizeof(shared_t));
        sh = NULL;
    }
    shm_unlink(SHM_NAME);
}

int ipc_is_clean(void)
{
    int fd;
    mqd_t q;

    fd = shm_open(SHM_NAME, O_RDONLY, 0);
    if (fd != -1) {
        close(fd);
        return 0;
    }
    q = mq_open(MQ_NAME, O_RDONLY);
    if (q != (mqd_t)-1) {
        mq_close(q);
        return 0;
    }
    return 1;
}

int runway_take(int id)
{
    int r;

    for (r = 0; r < sh->cfg.runways; r++) {
        if (sh->occupant[r] == -1) {
            sh->occupant[r] = id;
            return r;
        }
    }
    fprintf(stderr, "runway_take: no free runway for plane %d\n", id);
    exit(1);
}
