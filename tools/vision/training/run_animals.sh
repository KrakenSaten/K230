#!/usr/bin/env bash
# Unattended animals7 pipeline on an Apple Silicon Mac, start to finish:
#   1 tests       unit tests of the dataset code
#   2 select      candidate count, no images (selection.json)
#   3 dataset     download + build + checks (build_animal_dataset.py)
#   4 smoke       60 iterations on the real dataset with --parity: proves the
#                 MPS path computes what the CPU does before hours are spent;
#                 a failed parity switches the training to the CPU
#   5 train       train_loop.py, resumed from latest_ckpt.pth if there is one
#
# A step that succeeded leaves W/state/<step>.done and is skipped on a rerun.
# A step that fails writes W/state/FAILED (step, exit code, log tail) and the
# script WAITS: it checks every minute for W/control/retry (then reruns the
# failed step with the code as it is then) or W/control/stop (then exits).
# Nothing else is read from W/control. So a fix can be made while the owner
# is away and the run picks it up without anyone at the keyboard. To skip a
# step on a retry, create W/state/<step>.done (e.g. smoke.done with
# W/state/device = cpu to train on the CPU without the MPS smoke run).
#
# W/state/status.json: current step and its start time. Logs: W/logs/<step>.log.
# The Mac must not sleep: the script runs under caffeinate (plugged in, lid
# open; a locked screen is fine).
#
# Usage: bash run_animals.sh [W]    (W default ~/work/animals)
# macOS /bin/bash is 3.2: an empty array is "unbound" under set -u there, so
# optional arrays expand as ${a[@]+"${a[@]}"} (a 2026-12-03 run died on it).
# Environment: TRAIN_PY (default ~/work/k230-train/venv-train/bin/python),
#   MAX_EPOCH (150), BATCH (16), WORKERS (6), CAP (3000), CAP_CT (1500)
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
W=${1:-$HOME/work/animals}
mkdir -p "$W/state" "$W/logs" "$W/control" "$W/runs"
if [ -z "${CAFFEINATED:-}" ]; then
    export CAFFEINATED=1
    exec caffeinate -ims bash "$0" "$@"
fi
source "$HERE/PINS.env"
PY=${TRAIN_PY:-$HOME/work/k230-train/venv-train/bin/python}
MAX_EPOCH=${MAX_EPOCH:-150}
# 16, not 32: at batch 32 the multiscale sizes up to 640 px peak at ~7.3 GB of
# activations on MPS, which with ~6 GB of other MPS allocations exceeds the
# 13.3 GB an 18 GB Mac allows (OOM at iteration ~135, 2026-12-03). YOLOX
# scales the learning rate per image (basic_lr_per_img), so the schedule
# per image is unchanged.
BATCH=${BATCH:-16}
WORKERS=${WORKERS:-6}
CAP=${CAP:-3000}
CAP_CT=${CAP_CT:-1500}
DATA=$W/data/animals7_v1
RUN=$W/runs/animals7_r1
SMOKE=$W/runs/smoke_mps
export PYTHONPATH=$YOLOX_DIR DOORS_CLASS_SET=animals7 DOORS_TRAIN_DATA=$DATA DOORS_SEED=$DOORS_SEED
export PYTORCH_ENABLE_MPS_FALLBACK=0   # an op without an MPS kernel must fail, not run silently on the CPU

status() {  # step [note]
    printf '{"step": "%s", "since": "%s", "note": "%s", "pid": %d}\n' "$1" "$(date -u +%FT%TZ)" "${2:-}" $$ \
        > "$W/state/status.json"
}

run_step() {  # name command...
    local name=$1; shift
    [ -e "$W/state/$name.done" ] && { echo "== $name: done before, skipped"; return 0; }
    while true; do
        status "$name"
        echo "== $name: $(date)"
        # In a subshell: an error that ends the shell inside a step (set -u,
        # a failing cd) fails the step and reaches the retry loop instead of
        # ending the whole run.
        ( "$@" ) > "$W/logs/$name.log" 2>&1
        local rc=$?
        if [ $rc -eq 0 ]; then
            date -u +%FT%TZ > "$W/state/$name.done"
            rm -f "$W/state/FAILED"
            echo "== $name: ok"
            return 0
        fi
        { echo "step=$name"; echo "exit=$rc"; echo "time=$(date -u +%FT%TZ)"; echo "--- log tail"
          tail -40 "$W/logs/$name.log"; } > "$W/state/FAILED"
        cp "$W/logs/$name.log" "$W/logs/$name.failed.$(date +%s).log"
        echo "== $name: FAILED ($rc), waiting for $W/control/retry or stop"
        status "$name" "failed, waiting for control/retry or control/stop"
        while [ ! -e "$W/control/retry" ] && [ ! -e "$W/control/stop" ]; do sleep 60; done
        if [ -e "$W/control/stop" ]; then rm -f "$W/control/stop"; status "$name" "stopped"; exit $rc; fi
        rm -f "$W/control/retry"
    done
}

step_tests() {
    cd "$HERE" && "$PY" -m unittest tests.test_animal_dataset tests.test_dataset_pipeline
}

SRC_ARGS=(--coco-ann "$W/coco/annotations" --oi-meta "$W/openimages/meta" --ena24 "$W/lila/ena24.json"
          --cct-boxes "$W/lila/caltech_bboxes_20200316.json" --cct-labels "$W/lila/caltech_camera_traps.json"
          --raw "$W/raw" --cap-per-class "$CAP" --cap-camtrap "$CAP_CT")

step_select() {
    "$PY" "$HERE/data/build_animal_dataset.py" "${SRC_ARGS[@]}" --out "$W/selection_animals7" --no-download \
        && cat "$W/selection_animals7/selection.json"
}

step_dataset() {
    "$PY" "$HERE/data/build_animal_dataset.py" "${SRC_ARGS[@]}" --out "$DATA" --workers 12
}

step_smoke() {
    rm -rf "$SMOKE"
    "$PY" "$HERE/smoke_train.py" --exp "$HERE/exps/yolox_tiny_animals_416.py" --out "$SMOKE" \
        --device mps --iters 60 --batch 8 --workers 4 --fixed-lr 0.002 --parity
    local rc=$?
    # A parity failure (wrong MPS kernels) is not a reason to stop: train on the CPU.
    if [ $rc -ne 0 ] && grep -q '"ok": false' "$SMOKE"/*.json 2>/dev/null; then
        echo cpu > "$W/state/device"; echo "MPS parity failed: training on the CPU"; return 0
    fi
    [ $rc -eq 0 ] && echo mps > "$W/state/device"
    return $rc
}

step_train() {
    local dev; dev=$(cat "$W/state/device" 2>/dev/null || echo mps)
    mkdir -p "$RUN"
    # provenance of the uncommitted DOORS changes this run trains with
    (cd "$HERE" && git rev-parse HEAD && git status --porcelain -- . && git diff -- .) > "$RUN/doors_tree_$(date +%s).diff" 2>&1
    local resume=()
    if [ -e "$RUN/latest_ckpt.pth" ]; then
        resume=(--resume latest)
    elif [ -e "$RUN/run.json" ]; then  # a start that died before its first checkpoint
        mv "$RUN" "$RUN.nockpt.$(date +%s)" && mkdir -p "$RUN"
    fi
    # MPS: no allocator growth past the recommended working set (the default
    # 1.7x runs a 18 GB Mac into swap); train_loop.py stops after an epoch
    # with exit 75 when MPS memory has grown past its soft limit, and this
    # loop resumes it from latest_ckpt.pth at once (no retry needed).
    export PYTORCH_MPS_HIGH_WATERMARK_RATIO=${MPS_HIGH_WATERMARK:-1.0}
    # A memory stop that did not complete an epoch since the last one counts;
    # three in a row fail the step (no endless restarts without progress).
    local rc stuck=0 before after
    while true; do
        before=$(stat -f %m "$RUN/latest_ckpt.pth" 2>/dev/null || echo none)
        DOORS_MAX_EPOCH=$MAX_EPOCH "$PY" "$HERE/train_loop.py" --exp "$HERE/exps/yolox_tiny_animals_416.py" \
            --out "$RUN" --device "$dev" --batch "$BATCH" --workers "$WORKERS" ${resume[@]+"${resume[@]}"}
        rc=$?
        [ $rc -eq 75 ] || return $rc
        after=$(stat -f %m "$RUN/latest_ckpt.pth" 2>/dev/null || echo none)
        if [ "$after" = "$before" ]; then stuck=$((stuck + 1)); else stuck=0; fi
        [ $stuck -ge 3 ] && { echo "== train: 3 memory stops without a new epoch"; return 75; }
        [ "$after" = none ] && { echo "== train: memory stop before the first checkpoint"; return 75; }
        echo "== train: resuming after a memory stop, $(date)"
        resume=(--resume latest)
    done
}

echo "animals7 pipeline, W=$W, python=$PY, YOLOX=$YOLOX_DIR"
run_step tests step_tests
run_step select step_select
run_step dataset step_dataset
run_step smoke step_smoke
run_step train step_train
status finished
echo "== finished: $(date)"
