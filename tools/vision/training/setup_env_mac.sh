#!/usr/bin/env bash
# Training environment on an Apple Silicon Mac (MPS), the macOS counterpart
# of `setup_env.sh train-cpu`: same pins (PINS.env, requirements-train.txt),
# but torch from PyPI's macOS arm64 wheel, which carries MPS.
#
# Usage: setup_env_mac.sh WORKDIR
#   WORKDIR/venv-train: Python 3.10 (via uv), torch/torchvision at the pins,
#   requirements-train.txt, and the YOLOX source at the pinned commit.
# Then: source WORKDIR/venv-train/bin/activate; export PYTHONPATH=$YOLOX_DIR
#       python mps_check.py
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
source "$HERE/PINS.env"
[ "$(uname -s)/$(uname -m)" = "Darwin/arm64" ] || { echo "Apple Silicon macOS only" >&2; exit 2; }
command -v uv >/dev/null || { echo "uv not found (brew install uv)" >&2; exit 2; }
W=$(cd "$1" 2>/dev/null && pwd || { mkdir -p "$1" && cd "$1" && pwd; })
PY="$W/venv-train/bin/python"

[ -x "$PY" ] || uv venv -q --python "$PYTHON_VERSION" "$W/venv-train"
# One resolve with the torch pins, so nothing else can move torch (a first
# run on 2026-12-03 ended with torch 2.14.1 in the venv).
uv pip install -q --python "$PY" "torch==$TORCH_VERSION" "torchvision==$TORCHVISION_VERSION" \
    -r "$HERE/requirements-train.txt"
"$PY" - "$TORCH_VERSION" "$TORCHVISION_VERSION" <<'PYEOF'
import sys, torch, torchvision
want = sys.argv[1:]
got = [torch.__version__.split("+")[0], torchvision.__version__.split("+")[0]]
if got != want:
    raise SystemExit("torch/torchvision %s, pinned %s" % (got, want))
PYEOF

if [ ! -d "$YOLOX_DIR/.git" ]; then
    mkdir -p "$(dirname "$YOLOX_DIR")"
    git clone -q "$YOLOX_REPO" "$YOLOX_DIR"
fi
git -C "$YOLOX_DIR" fetch -q origin "$YOLOX_COMMIT" 2>/dev/null || true
git -C "$YOLOX_DIR" checkout -q "$YOLOX_COMMIT"
test "$(git -C "$YOLOX_DIR" rev-parse HEAD)" = "$YOLOX_COMMIT"

"$PY" -c "import torch, torchvision; print('torch', torch.__version__, 'torchvision', torchvision.__version__, 'mps', torch.backends.mps.is_available())"
echo "YOLOX at $YOLOX_COMMIT ($YOLOX_DIR)"
echo "venv: $W/venv-train"
