#!/usr/bin/env python3
"""DOORS' decoder on a released detector's own outputs, float and simulator.

For each picture: letterbox it as DOORS' AI2D does (u8 NCHW RGB, top-left,
pad 114), run the release's model.onnx (float, the swapRB the kmodel does
applied by hand, as compile_kmodel.py) and model.kmodel in the nncase
simulator, write both outputs as raw float32, and feed each to
decoder_check (DOORS' own vision_decode / vision_nms / vision_labels from
DOORS_ROOT) with the model's class names as a .labels sidecar made from
model.onnx.json "classes" - the file pos-vision reads beside the kmodel.

What it shows: the tensor layout [1, 4 + classes, rows] is accepted, no row
is refused, the classes get the model's names, and float and simulator
agree on what is found. What it does not show: anything about the KPU (the
simulator is not the device) or accuracy (a handful of pictures).

Usage (the nncase 2.11.0 environment: numpy, cv2, onnxruntime, nncase):
  check_release.py --release DIR --decoder-check BIN --out DIR [--size 416] IMAGE...
    DIR holds model.onnx, model.kmodel, model.onnx.json (gh release download)
Writes OUT/<stem>.onnx.f32, OUT/<stem>.sim.f32, OUT/model.labels and
OUT/decoder_check_release.json; exit 0 when every run was accepted with no
bad rows.
"""
import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

import cv2
import numpy as np


def letterbox(rgb, size):
    """RGB HxWx3 -> u8 NCHW RGB [1,3,size,size], top-left, pad 114 (DOORS AI2D)."""
    h, w = rgb.shape[:2]
    r = min(size / w, size / h)
    nw, nh = int(round(w * r)), int(round(h * r))
    out = np.full((size, size, 3), 114, np.uint8)
    out[:nh, :nw] = cv2.resize(rgb, (nw, nh), interpolation=cv2.INTER_LINEAR)
    return out.transpose(2, 0, 1)[None].copy()


def sim_run(kbytes, x):
    import nncase

    sim = nncase.Simulator()
    sim.load_model(kbytes)
    sim.set_input_tensor(0, nncase.RuntimeTensor.from_numpy(x))
    sim.run()
    return sim.get_output_tensor(0).to_numpy()


def decode(binary, tensor, size, w, h, labels):
    r = subprocess.run([str(binary), str(tensor), str(size), str(w), str(h), "350", str(labels)],
                       capture_output=True, text=True)
    try:
        out = json.loads(r.stdout)
    except json.JSONDecodeError:
        out = {"accepted": False, "stdout": r.stdout, "stderr": r.stderr}
    out["exit"] = r.returncode
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", required=True)
    ap.add_argument("--decoder-check", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--size", type=int, default=416)
    ap.add_argument("images", nargs="+")
    a = ap.parse_args()
    import onnxruntime as ort

    rel, out = Path(a.release), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    meta = json.loads((rel / "model.onnx.json").read_text())
    kb = (rel / "model.kmodel").read_bytes()
    size = a.size
    classes = meta["classes"]
    labels = out / "model.labels"
    labels.write_text("".join(c + "\n" for c in classes))
    sess = ort.InferenceSession(str(rel / "model.onnx"), providers=["CPUExecutionProvider"])
    res = {"kmodel_sha256": hashlib.sha256(kb).hexdigest(), "classes": classes, "pictures": {}}
    ok = True
    for p in a.images:
        bgr = cv2.imread(p)
        if bgr is None:
            raise SystemExit("cannot read %s" % p)
        rgb = cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB)
        x = letterbox(rgb, size)
        f = sess.run(None, {sess.get_inputs()[0].name: np.ascontiguousarray(x[:, ::-1].astype(np.float32))})[0]
        q = sim_run(kb, x)
        stem = Path(p).stem
        f.astype("<f4").tofile(out / (stem + ".onnx.f32"))
        q.astype("<f4").tofile(out / (stem + ".sim.f32"))
        h, w = rgb.shape[:2]
        entry = {"frame_wh": [w, h], "onnx_shape": list(f.shape), "sim_shape": list(q.shape),
                 "max_score_err": round(float(np.abs(f[0, 4:] - q[0, 4:]).max()), 4),
                 "onnx": decode(a.decoder_check, out / (stem + ".onnx.f32"), size, w, h, labels),
                 "sim": decode(a.decoder_check, out / (stem + ".sim.f32"), size, w, h, labels)}
        for k in ("onnx", "sim"):
            d = entry[k]
            ok = ok and d["exit"] == 0 and d.get("accepted") and d.get("bad_rows") == 0
        res["pictures"][Path(p).name] = entry
        print("%s: onnx %s | sim %s" % (Path(p).name,
              ", ".join("%s %d%%" % (d["label"], d["conf"] // 10) for d in entry["onnx"].get("dets", [])) or "-",
              ", ".join("%s %d%%" % (d["label"], d["conf"] // 10) for d in entry["sim"].get("dets", [])) or "-"))
    res["all_accepted"] = ok
    (out / "decoder_check_release.json").write_text(json.dumps(res, indent=1))
    print(json.dumps({"all_accepted": ok}))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
