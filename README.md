# CSE325 Group 2 — Airport Runway Control

CSE325 Operating Systems · East West University · Fall 2026
Repository: https://github.com/siamso/CSE325-G2-runway

## Group members

| Member | ID | Parts of the code |
|---|---|---|
| Siam Ahmed | 2024-3-60-156 | `Makefile`, `.gitignore`, `include/common.h` (shared structs, constants, IPC names), `src/ipc.c` (create/destroy shared memory, semaphores, message queue), `src/plane.c`: plane loop, `nosync` and `sem_fifo` modes, experiment results in `results/` |
| Monjurul Hasan | 2024-3-60-709 | `include/monitor.h` + `src/monitor.c` (monitor library from semaphores), `src/plane.c`: `monitor` mode (`request_land`, `request_takeoff`, `release`), `src/stats.c` (statistics, CHECK lines, CSV) |
| Asraful Islam | 2024-3-60-209 | `src/tower.c` (control tower and bonus K-rule), `src/plane.c`: tower client (request/release messages, grant semaphore), `scripts/run_experiments.sh` (experiments E1–E5) |
| Farabe Hossain | 2024-3-60-795 | `src/main.c` (coordinator: options, fork/wait, Ctrl+C clean-up), `src/plane.c`: `sem` mode (landing-priority gates), `README.md` |

## What the program does

An airport has **R runways**. **L landing planes** and **T take-off planes** are separate processes. Each plane repeats:

* Landing plane: fly (random 0–5 ms) → ask to land → use runway 3 ms → release.
* Take-off plane: board (random 0–5 ms) → ask to take off → use runway 2 ms → release.

Rules: only one plane per runway, landings go before waiting take-offs (fuel), and take-offs should not wait forever.

The same airport is run in five **modes**:

| Mode | How runways are controlled | Safe? | Landing priority? |
|---|---|---|---|
| `nosync` | no control: plane *i* takes runway *i mod R* | no (collisions on purpose) | no |
| `sem_fifo` | one counting semaphore `runways` = R | yes | no |
| `sem` | semaphores with a landing gate and a take-off gate | yes | yes |
| `monitor` | monitor `RunwayControl` built from semaphores | yes | yes |
| `tower` | planes send messages to a control-tower process | yes | yes |

Only processes (`fork()`) and IPC are used: POSIX shared memory, POSIX semaphores and a POSIX message queue. No threads.

## 1. Requirements

Linux or WSL2 (Ubuntu) with gcc and make:

```bash
sudo apt update
sudo apt install -y build-essential
```

## 2. Get the code

```bash
git clone https://github.com/siamso/CSE325-G2-runway.git
cd CSE325-G2-runway
```

If the files came from Windows, fix the line endings once:

```bash
sed -i 's/\r$//' Makefile scripts/run_experiments.sh src/*.c include/*.h
chmod +x scripts/run_experiments.sh
```

## 3. Build

```bash
make clean && make
```

**Look for:** only `gcc ...` lines and **no warnings**. The program is created as `./runway`.

## 4. Run

```bash
./runway --mode=sem
./runway --mode=monitor
./runway --mode=tower
./runway --mode=sem_fifo
./runway --mode=nosync
```

Short demo that prints every event:

```bash
./runway --mode=sem --ops=5 --verbose
```

Or simply `make run` for one default demo.

## 5. Test

```bash
make test
```

This runs `sem_fifo`, `sem`, `monitor` and `tower` once and prints only the CHECK lines.

**Look for:** every line says `PASS`, and the last line is `make test: all CHECKs PASS`.

### What the CHECK lines mean

| CHECK | PASS means |
|---|---|
| `one_per_runway` | no runway ever had two planes at the same time |
| `max_R` | never more than R planes on the runways |
| `all_done` | every landing and take-off finished: (L+T) × ops |
| `priority` | no take-off was granted while a landing was waiting (`sem`, `monitor`, `tower`) |
| `ipc_clean` | shared memory and message queue were removed at the end |

### Expected failure in `nosync`

`nosync` has no synchronization, so it **must fail**. This proves that synchronization is needed:

```
CHECK one_per_runway: FAIL (1326 collisions: two planes on one runway)
CHECK max_R: FAIL (1436 grants with more than 2 planes on runways)
```

### Clean-up check

After any run, nothing of ours should be left:

```bash
ls /dev/shm; ls /dev/mqueue; ipcs
```

**Look for:** no `cse325_g2_shm` and no `cse325_g2_req`.

Ctrl+C also cleans up: start `./runway --mode=tower --ops=2000`, press Ctrl+C, and the program prints `stopped: children killed, IPC objects removed`.

## 6. Experiments

```bash
./scripts/run_experiments.sh            # all experiments E1-E5, 5 runs each
./scripts/run_experiments.sh E2         # only one experiment
RUNS=10 ./scripts/run_experiments.sh    # more repeats
```

Takes about 10–20 minutes. Results go to `results/`:

| File | Experiment |
|---|---|
| `E1.csv` | `nosync` vs `sem`, R = 1, 2 — how many collisions without synchronization |
| `E2.csv` | R = 1..4 with `sem`, `monitor`, `tower` — when does another runway stop helping |
| `E3.csv` | 20 / 50 / 80 % landings, R = 2 — do take-offs starve (also `tower` with bonus K = 4) |
| `E4.csv` | 2, 4, 8, 16 planes with `sem`, `monitor`, `tower` — cost of the central tower |
| `E5.csv` | `sem_fifo`, `sem`, `monitor` at default load and R = 1 — semaphores vs monitor |
| `E5_loc.csv` | lines of synchronization code per mode |
| `machine.txt` | CPU, cores, RAM, kernel, gcc, WSL2 |

**Look for:** every run prints `all CHECKs PASS`, except E1 `nosync` runs, which print `CHECK FAIL` on purpose.

Quick look at a result file:

```bash
head results/E1.csv
```

## 7. All options

Options work with one or two dashes (`-mode=sem` or `--mode=sem`). An unknown option prints the usage message.

| Option | Default | Meaning |
|---|---|---|
| `--mode=NAME` | `sem` | `nosync`, `sem_fifo`, `sem`, `monitor` or `tower` |
| `--runways=R` | 2 | number of runways (1–16) |
| `--land=L` | 4 | landing plane processes |
| `--takeoff=T` | 4 | take-off plane processes (L+T at most 64) |
| `--ops=N` | 200 | landings or take-offs per plane |
| `--items=N` | – | total work items, split evenly over all planes |
| `--seconds=S` | – | run for S seconds instead of a fixed number of items |
| `--fuel=F` | 50 | fuel limit in ms: a landing that waits longer is a fuel emergency |
| `--seed=S` | 325 | random seed, makes runs reproducible |
| `--bonus-k=K` | 0 (off) | tower only: after K landings in a row, let one waiting take-off go if no landing has waited longer than F/2 |
| `--csv=FILE` | – | append one result row to FILE |
| `--trace=FILE` | – | write every operation (plane, runway, request time, grant time, wait) to FILE |
| `--experiment=E` | `none` | experiment label in the CSV row |
| `--param-name=P` | `none` | parameter name in the CSV row |
| `--param-value=V` | `none` | parameter value in the CSV row |
| `--run=N` | 1 | run number in the CSV row |
| `--verbose` | off | print every event; keep it off for measurements |
| `--help` | | show the usage message |

Exit code: 0 when every CHECK passes, 1 otherwise.

Examples:

```bash
./runway --mode=monitor --runways=3
./runway --mode=tower --land=8 --takeoff=2 --bonus-k=4
./runway --mode=sem --csv=my.csv --trace=ops.trace.csv
```

## 8. Reading the summary

| Line | Meaning |
|---|---|
| `elapsed time` | total run time |
| `operations` | landings, take-offs and total completed |
| `throughput` | operations per second |
| `wait landing` / `wait take-off` | average and maximum time from request to grant |
| `runway utilisation` | % of time the runways were in use (over 100 % in `nosync` means planes overlapped) |
| `runway N used` | how many times each runway was used |
| `fuel emergencies` | landings that waited longer than the fuel limit |
| `sem ops per op` | semaphore operations per completed landing or take-off |

## 9. CSV format

One row per run. The first 12 columns are the same for every group:

```
group,experiment,mode,param_name,param_value,run,elapsed_s,ops,throughput_ops_s,avg_wait_ms,max_wait_ms,violations,
collisions,fuel_emergencies,wait_land_ms,wait_take_ms,max_wait_take_ms,max_wait_land_ms,utilisation_pct,
sem_ops_per_op,bonus_grants,runways,land,takeoff
```

## 10. Code layout

```
include/common.h            shared structs, constants, IPC names
include/monitor.h           monitor library interface
src/main.c                  coordinator: options, creates IPC, forks, waits, summary
src/plane.c                 plane process and the runway logic of every mode
src/tower.c                 control-tower process (tower mode)
src/monitor.c               monitor library from semaphores (Hoare, signal-and-wait)
src/ipc.c                   create / destroy shared memory, semaphores, message queue
src/stats.c                 timing, statistics, CHECK lines, CSV and trace output
scripts/run_experiments.sh  runs E1-E5 and writes results/*.csv
results/                    CSV files from our runs
```

## 11. IPC objects

| Name | Mechanism | Used for |
|---|---|---|
| `/cse325_g2_shm` | POSIX shared memory | runway table, statistics, all semaphores and monitors |
| `runways` | POSIX semaphore (value R) | free runways in `sem_fifo` |
| `mutex`, `land_gate`, `take_gate` | POSIX semaphores | landing-priority gate in `sem` |
| `mon`, `land_ok`, `take_ok` | monitor from semaphores | `monitor` mode |
| `/cse325_g2_req` | POSIX message queue | requests and releases sent to the tower |
| `grant[i]` | one POSIX semaphore per plane | tower wakes exactly the plane it granted |

Everything is removed at the end of every run and on Ctrl+C. `make clean` also removes leftovers.

## 12. Sample output

```
$ ./runway --mode=sem
runway: mode=sem R=2 L=4 T=4 ops=200 fuel=50ms seed=325

=== Summary: mode=sem R=2 L=4 T=4 seed=325 ===
elapsed time       : 2.374 s
operations         : 800 landings, 800 take-offs, 1600 total
throughput         : 674.0 ops/s
wait landing       : avg 1.644 ms, max 6.359 ms
wait take-off      : avg 6.756 ms, max 50.778 ms
wait all           : avg 4.200 ms, max 50.778 ms
runway utilisation : 89.9 %
runway 0  used    : 814 times
runway 1  used    : 786 times
fuel emergencies   : 0 (landing waited more than 50 ms)
sem ops per op     : 9.63

CHECK one_per_runway: PASS
CHECK max_R: PASS
CHECK all_done: PASS (1600 of 1600)
CHECK priority: PASS
CHECK ipc_clean: PASS
```
