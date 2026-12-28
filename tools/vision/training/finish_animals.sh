#!/usr/bin/env bash
# After run_animals.sh: test-set evaluation, ONNX export and kmodel compile
# of the animals7 model, on the Mac. Everything goes to RUN/export/.
#
#   1 eval     best_ckpt.pth on the TEST split (first use of it), per class,
#              and on two subsets: camera traps (ENA24 + CCT: fixed cameras,
#              dusk, night/IR) and photos (COCO + Open Images)
#   2 onnx     export_onnx.py, native layout [1, 4 + 7, rows] (animals7 has
#              no COCO-80 indices), checked against PyTorch with onnxruntime
#   3 kmodel   compile_kmodel.py in the nncase 2.11.0 container (the DOORS
#              runtime's version; k230-vision/scripts/k230.sh, Rosetta),
#              a16/w8, compiled twice for determinism, simulator vs float on
#              5 validation pictures. Calibration: 100 TRAINING images,
#              seeded (never val/test).
# DOORS' decoder check is not run here: after the export, run
# decoder_check/check_release.py on the release files (ONNX and simulator
# outputs through DOORS' decoder with the model's .labels; it needs a DOORS
# tree with vision_labels.h's sidecar API as DOORS_ROOT).
#
# Usage: bash finish_animals.sh [W]   (W default ~/work/animals)
#   ONLY_KMODEL=1 runs step 3 only (on RUN/export/model.onnx from step 2).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
W=${1:-$HOME/work/animals}
source "$HERE/PINS.env"
PY=${TRAIN_PY:-$HOME/work/k230-train/venv-train/bin/python}
K230=${K230_SH:-$HOME/dev/k230-vision/scripts/k230.sh}
DATA=$W/data/animals7_v1
RUN=$W/runs/animals7_r1
CKPT=$RUN/best_ckpt.pth
OUT=$RUN/export
EXP=$HERE/exps/yolox_tiny_animals_416.py
mkdir -p "$OUT"
export PYTHONPATH=$YOLOX_DIR DOORS_CLASS_SET=animals7 DOORS_TRAIN_DATA=$DATA DOORS_SEED=$DOORS_SEED
export PYTORCH_MPS_HIGH_WATERMARK_RATIO=1.0
log() { echo "== $* ($(date +%H:%M:%S))"; }

if [ "${ONLY_KMODEL:-0}" != 1 ]; then
log "1 eval: test split"
"$PY" "$HERE/eval/animals_subsets.py" "$DATA" --split test > "$OUT/test_subsets.json"
for sub in "" _camtrap _photo; do
    DOORS_EVAL_SPLIT=test DOORS_EVAL_ANN="animals_test$sub.json" \
        "$PY" "$HERE/train_loop.py" --exp "$EXP" --eval-only "$CKPT" --device mps --batch 16 --workers 4 \
        > "$OUT/test${sub:-_all}.json" 2> "$OUT/test${sub:-_all}.log" \
        || { tail -20 "$OUT/test${sub:-_all}.log"; exit 1; }
done
"$PY" - "$OUT" <<'EOF'
import json, sys
from pathlib import Path
out = Path(sys.argv[1])
def last_json(p):  # train_loop prints the metrics as the last JSON object
    t = p.read_text(); return json.loads(t[t.index("{\n"):])
rows = {}
for sub in ("all", "camtrap", "photo"):
    m = last_json(out / ("test_%s.json" % sub))
    rows[sub] = {"images": m.get("images"), "map50_95": round(m["map50_95"], 3), "map50": round(m["map50"], 3),
                 "precision": round(m["precision"], 3), "recall": round(m["recall"], 3),
                 "per_class_ap50_95": {k: round(v["ap50_95"], 3) for k, v in m["per_class"].items()},
                 "per_class_ap50": {k: round(v["ap50"], 3) for k, v in m["per_class"].items()},
                 "per_class_gt": {k: v.get("gt") for k, v in m["per_class"].items()}}
(out / "test_summary.json").write_text(json.dumps(rows, indent=1))
print(json.dumps(rows, indent=1))
EOF

log "2 onnx"
"$PY" "$HERE/export_onnx.py" --exp "$EXP" --ckpt "$CKPT" --out "$OUT/model.onnx" > "$OUT/export.log" 2>&1 \
    || { tail -30 "$OUT/export.log"; exit 1; }
tail -25 "$OUT/export.log"
fi

log "3 kmodel: container image (cached layers; rebuilt when the Dockerfile changed)"
bash "$K230" build > "$OUT/image_build.log" 2>&1 || { tail -20 "$OUT/image_build.log"; exit 1; }

log "3 kmodel"
# Lists with paths relative to $HOME: the container mounts $HOME at /work.
"$PY" - "$DATA" "$HOME" "$OUT" <<'EOF'
import json, os, random, sys
from pathlib import Path
d, home, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
rel = lambda p: os.path.relpath(p, home)
m = json.loads((d / "manifest.json").read_text())
imgs = sorted(i["file_name"] for i in json.loads((d / "annotations/animals_train.json").read_text())["images"])
random.Random(m["seed"]).shuffle(imgs)
(out / "calib.txt").write_text("\n".join(rel(d / "train2017" / f) for f in sorted(imgs[:100])) + "\n")
val = sorted(i["file_name"] for i in json.loads((d / "annotations/animals_val.json").read_text())["images"])
(out / "check.txt").write_text("\n".join(rel(d / "val2017" / f) for f in val[:5]) + "\n")
EOF
R_OUT=$("$PY" -c "import os,sys;print(os.path.relpath(sys.argv[1], sys.argv[2]))" "$OUT" "$HOME")
R_HERE=$("$PY" -c "import os,sys;print(os.path.relpath(sys.argv[1], sys.argv[2]))" "$HERE" "$HOME")
(cd "$HOME" && bash "$K230" python3 "$R_HERE/compile_kmodel.py" --onnx "$R_OUT/model.onnx" \
    --out "$R_OUT/model.kmodel" --calib-list "$R_OUT/calib.txt" --check-images "$R_OUT/check.txt" --twice) \
    > "$OUT/compile.log" 2>&1 || { tail -30 "$OUT/compile.log"; exit 1; }
"$PY" - "$OUT" <<'EOF'
import json, sys
from pathlib import Path
k = json.loads((Path(sys.argv[1]) / "model.kmodel.json").read_text())
print(json.dumps({"kmodel_bytes": k["kmodel_bytes"], "kmodel_sha256": k["kmodel_sha256"],
                  "deterministic": k.get("deterministic"), "compile_s": k["compile_s"],
                  "nncase": k["nncase"], "sim_vs_float": k.get("sim_vs_float")}, indent=1))
EOF
log "done: $OUT"
