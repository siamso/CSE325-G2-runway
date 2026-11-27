#!/usr/bin/env bash

cd "$(dirname "$0")/.." || exit 1

BIN=./runway
OUT=results
RUNS=${RUNS:-5}
TOTAL_E3=10
BONUS_K=4

if [ ! -x "$BIN" ]; then
    echo "error: $BIN not found, run 'make' first" >&2
    exit 1
fi
mkdir -p "$OUT"

run() {
    local exp=$1 mode=$2 pname=$3 pval=$4 r=$5
    shift 5
    "$BIN" --mode="$mode" --experiment="$exp" --param-name="$pname" \
           --param-value="$pval" --run="$r" --csv="$OUT/$exp.csv" "$@" > /dev/null
    local status=$?
    if [ $status -eq 0 ]; then
        echo "  $exp mode=$mode $pname=$pval run=$r/$RUNS: all CHECKs PASS"
    else
        echo "  $exp mode=$mode $pname=$pval run=$r/$RUNS: CHECK FAIL (exit $status)"
    fi
}

machine_info() {
    {
        echo "date: $(date)"
        lscpu | grep -E '^(Model name|CPU\(s\))'
        echo "nproc: $(nproc)"
        free -h | head -n 2
        echo "kernel: $(uname -r)"
        grep -E '^PRETTY_NAME' /etc/os-release
        gcc --version | head -n 1
        if grep -qi microsoft /proc/version; then echo "WSL2: yes"; else echo "WSL2: no"; fi
        echo "runs per configuration: $RUNS"
    } > "$OUT/machine.txt"
    echo "machine info written to $OUT/machine.txt"
}

e1() {
    echo "E1: why synchronization? (nosync vs sem, R = 1, 2)"
    rm -f "$OUT/E1.csv"
    for mode in nosync sem; do
        for R in 1 2; do
            for r in $(seq 1 "$RUNS"); do
                run E1 "$mode" R "$R" "$r" --runways="$R"
            done
        done
    done
}

e2() {
    echo "E2: number of runways (R = 1..4)"
    rm -f "$OUT/E2.csv"
    for mode in sem monitor tower; do
        for R in 1 2 3 4; do
            for r in $(seq 1 "$RUNS"); do
                run E2 "$mode" R "$R" "$r" --runways="$R"
            done
        done
    done
}

e3() {
    echo "E3: traffic mix and starvation ($TOTAL_E3 planes, R = 2)"
    rm -f "$OUT/E3.csv"
    for share in 20 50 80; do
        L=$((TOTAL_E3 * share / 100))
        T=$((TOTAL_E3 - L))
        for mode in sem monitor tower; do
            for r in $(seq 1 "$RUNS"); do
                run E3 "$mode" land_share "$share" "$r" --runways=2 --land="$L" --takeoff="$T"
            done
        done
        for r in $(seq 1 "$RUNS"); do
            run E3 tower land_share "$share" "$r" --runways=2 --land="$L" --takeoff="$T" \
                --bonus-k="$BONUS_K"
        done
    done
}

e4() {
    echo "E4: distributed vs tower (L+T = 2, 4, 8, 16)"
    rm -f "$OUT/E4.csv"
    for n in 2 4 8 16; do
        L=$((n / 2))
        T=$((n - L))
        for mode in sem monitor tower; do
            for r in $(seq 1 "$RUNS"); do
                run E4 "$mode" planes "$n" "$r" --land="$L" --takeoff="$T"
            done
        done
    done
}

sync_loc() {
    awk -v first="$1" -v last="$2" '
        $0 ~ "^static .*[ *]" first "\\(" { inside = 1 }
        inside && NF > 0 { n++ }
        inside && $0 ~ "^static .*[ *]" last "\\(" { at_last = 1 }
        inside && at_last && /^}/ { inside = 0; at_last = 0 }
        END { print n + 0 }' src/plane.c
}

e5() {
    echo "E5: semaphores vs monitor (default load and heaviest E2 load R = 1)"
    rm -f "$OUT/E5.csv"
    for mode in sem_fifo sem monitor; do
        for r in $(seq 1 "$RUNS"); do
            run E5 "$mode" load default "$r"
            run E5 "$mode" load heavy_R1 "$r" --runways=1
        done
    done

    local lib
    lib=$(grep -cv '^[[:space:]]*$' src/monitor.c)
    {
        echo "mode,sync_code_loc,monitor_library_loc,total_loc"
        n=$(sync_loc acquire_fifo release_fifo)
        echo "sem_fifo,$n,0,$n"
        n=$(sync_loc acquire_sem release_sem)
        echo "sem,$n,0,$n"
        n=$(sync_loc request_land release)
        echo "monitor,$n,$lib,$((n + lib))"
    } > "$OUT/E5_loc.csv"
    echo "lines of code written to $OUT/E5_loc.csv"
}

if [ $# -eq 0 ]; then
    set -- E1 E2 E3 E4 E5
fi

machine_info
for e in "$@"; do
    case "$e" in
        E1) e1 ;;
        E2) e2 ;;
        E3) e3 ;;
        E4) e4 ;;
        E5) e5 ;;
        *) echo "unknown experiment '$e' (use E1..E5)" >&2; exit 2 ;;
    esac
done
echo "done. CSV files are in $OUT/"
