#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <getopt.h>
#include <sys/wait.h>

static pid_t kids[MAX_PLANES + 1];
static volatile sig_atomic_t nkids = 0;

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s [options]\n"
            "  --mode=NAME       nosync | sem_fifo | sem | monitor | tower (default sem)\n"
            "  --runways=R       number of runways (default 2)\n"
            "  --land=L          landing plane processes (default 4)\n"
            "  --takeoff=T       take-off plane processes (default 4)\n"
            "  --ops=N           landings or take-offs per plane (default 200)\n"
            "  --items=N         total work items, split evenly over all planes\n"
            "  --seconds=S       run for S seconds instead of a fixed number of items\n"
            "  --fuel=F          fuel limit in ms (default 50)\n"
            "  --seed=S          random seed (default 325)\n"
            "  --bonus-k=K       tower only: after K landings in a row let one take-off go (default 0 = off)\n"
            "  --csv=FILE        append one result row to FILE\n"
            "  --trace=FILE      write every operation (plane, runway, request and grant time) to FILE\n"
            "  --experiment=E    experiment label for the CSV row\n"
            "  --param-name=P    parameter name for the CSV row\n"
            "  --param-value=V   parameter value for the CSV row\n"
            "  --run=N           run number for the CSV row (default 1)\n"
            "  --verbose         print every event\n"
            "  --help            show this message\n",
            prog);
}

static long to_long(const char *s, const char *name)
{
    char *end;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < 0) {
        fprintf(stderr, "invalid value for --%s: '%s'\n", name, s);
        exit(2);
    }
    return v;
}

static int parse_mode(const char *s)
{
    int i;

    for (i = 0; i < MODE_COUNT; i++)
        if (strcmp(s, mode_name(i)) == 0)
            return i;
    return -1;
}

static void stop_all(int sig)
{
    const char msg[] = "\nstopped: children killed, IPC objects removed\n";
    ssize_t w;
    int i;

    (void)sig;
    for (i = 0; i < nkids; i++)
        kill(kids[i], SIGKILL);
    while (wait(NULL) > 0) {
    }
    ipc_destroy();
    w = write(STDERR_FILENO, msg, sizeof msg - 1);
    (void)w;
    _exit(130);
}

static void spawn(int id, int cls)
{
    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");
        stop_all(0);
    }
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        if (id < 0)
            tower_run();
        else
            plane_run(id, cls);
        exit(0);
    }
    kids[nkids] = pid;
    nkids = nkids + 1;
}

int main(int argc, char **argv)
{
    static struct option longopts[] = {
        { "mode",        required_argument, 0, 'm' },
        { "runways",     required_argument, 0, 'R' },
        { "land",        required_argument, 0, 'L' },
        { "takeoff",     required_argument, 0, 'T' },
        { "ops",         required_argument, 0, 'o' },
        { "items",       required_argument, 0, 'i' },
        { "seconds",     required_argument, 0, 's' },
        { "fuel",        required_argument, 0, 'F' },
        { "seed",        required_argument, 0, 'S' },
        { "bonus-k",     required_argument, 0, 'K' },
        { "csv",         required_argument, 0, 'c' },
        { "trace",       required_argument, 0, 'x' },
        { "experiment",  required_argument, 0, 'e' },
        { "param-name",  required_argument, 0, 'n' },
        { "param-value", required_argument, 0, 'v' },
        { "run",         required_argument, 0, 'r' },
        { "verbose",     no_argument,       0, 'V' },
        { "help",        no_argument,       0, 'h' },
        { 0, 0, 0, 0 }
    };
    config_t cfg;
    outopt_t out;
    struct sigaction sa;
    sigset_t block;
    shared_t *copy;
    double seconds = 0;
    long items = 0, t0, elapsed, viol;
    int opt, i, children_ok = 1, clean;

    memset(&cfg, 0, sizeof cfg);
    cfg.mode = MODE_SEM;
    cfg.runways = 2;
    cfg.land = 4;
    cfg.takeoff = 4;
    cfg.ops = 200;
    cfg.fuel_ms = 50;
    cfg.seed = 325;

    memset(&out, 0, sizeof out);
    out.experiment = "none";
    out.param_name = "none";
    out.param_value = "none";
    out.run = 1;

    while ((opt = getopt_long_only(argc, argv, "", longopts, NULL)) != -1) {
        switch (opt) {
        case 'm':
            cfg.mode = parse_mode(optarg);
            if (cfg.mode < 0) {
                fprintf(stderr, "unknown mode '%s'\n", optarg);
                usage(argv[0]);
                return 2;
            }
            break;
        case 'R': cfg.runways = (int)to_long(optarg, "runways"); break;
        case 'L': cfg.land = (int)to_long(optarg, "land"); break;
        case 'T': cfg.takeoff = (int)to_long(optarg, "takeoff"); break;
        case 'o': cfg.ops = to_long(optarg, "ops"); break;
        case 'i': items = to_long(optarg, "items"); break;
        case 's':
            seconds = atof(optarg);
            if (seconds <= 0) {
                fprintf(stderr, "invalid value for --seconds: '%s'\n", optarg);
                return 2;
            }
            break;
        case 'F': cfg.fuel_ms = to_long(optarg, "fuel"); break;
        case 'S': cfg.seed = to_long(optarg, "seed"); break;
        case 'K': cfg.bonus_k = (int)to_long(optarg, "bonus-k"); break;
        case 'c': out.csv = optarg; break;
        case 'x': out.trace = optarg; break;
        case 'e': out.experiment = optarg; break;
        case 'n': out.param_name = optarg; break;
        case 'v': out.param_value = optarg; break;
        case 'r': out.run = (int)to_long(optarg, "run"); break;
        case 'V': cfg.verbose = 1; break;
        case 'h': usage(argv[0]); return 0;
        default:  usage(argv[0]); return 2;
        }
    }
    if (optind < argc) {
        fprintf(stderr, "unexpected argument '%s'\n", argv[optind]);
        usage(argv[0]);
        return 2;
    }

    if (cfg.runways < 1 || cfg.runways > MAX_RUNWAYS) {
        fprintf(stderr, "--runways must be 1..%d\n", MAX_RUNWAYS);
        return 2;
    }
    if (cfg.land + cfg.takeoff < 1 || cfg.land + cfg.takeoff > MAX_PLANES) {
        fprintf(stderr, "--land + --takeoff must be 1..%d\n", MAX_PLANES);
        return 2;
    }
    if (items > 0) {
        cfg.ops = items / (cfg.land + cfg.takeoff);
        if (cfg.ops < 1)
            cfg.ops = 1;
    }
    if (cfg.ops < 1) {
        fprintf(stderr, "--ops must be at least 1\n");
        return 2;
    }

    setvbuf(stdout, NULL, _IONBF, 0);

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = stop_all;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (ipc_create(&cfg) == -1)
        return 1;

    t0 = now_ns();
    sh->cfg.start_ns = t0;
    if (seconds > 0)
        sh->cfg.deadline_ns = t0 + (long)(seconds * 1e9);

    printf("runway: mode=%s R=%d L=%d T=%d ", mode_name(cfg.mode), cfg.runways, cfg.land,
           cfg.takeoff);
    if (seconds > 0)
        printf("seconds=%.1f ", seconds);
    else
        printf("ops=%ld ", cfg.ops);
    printf("fuel=%ldms seed=%ld%s\n", cfg.fuel_ms, cfg.seed, cfg.verbose ? " verbose" : "");

    if (cfg.mode == MODE_TOWER)
        spawn(-1, 0);
    for (i = 0; i < cfg.land; i++)
        spawn(i, LAND);
    for (i = 0; i < cfg.takeoff; i++)
        spawn(cfg.land + i, TAKE);

    for (i = 0; i < nkids; i++) {
        int st;
        if (waitpid(kids[i], &st, 0) == -1 || !WIFEXITED(st) || WEXITSTATUS(st) != 0)
            children_ok = 0;
    }
    elapsed = now_ns() - t0;

    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    sigprocmask(SIG_BLOCK, &block, NULL);

    copy = malloc(sizeof(shared_t));
    if (copy == NULL) {
        perror("malloc");
        ipc_destroy();
        return 1;
    }
    memcpy(copy, sh, sizeof(shared_t));
    ipc_destroy();
    clean = ipc_is_clean();

    viol = stats_report(copy, elapsed, children_ok, clean, &out);
    free(copy);
    return viol == 0 ? 0 : 1;
}
