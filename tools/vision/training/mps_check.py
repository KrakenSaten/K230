#!/usr/bin/env python3
"""Apple GPU (MPS) check before any training on an Apple Silicon Mac.

The MPS counterpart of xpu_check.py. Proves that PyTorch runs on the Apple
GPU and computes what the CPU computes:
  - torch.backends.mps is built and available
  - tensors allocated on mps report device type mps; the allocator grows
  - a matmul on mps matches the CPU
  - torch.nonzero and boolean-mask indexing match the CPU (YOLOX's label
    assignment is built on them; xpu_check.py found them wrong on one XPU
    stack, so they are checked here too)
  - a small conv/backward/SGD step runs on mps
  - YOLOX parity (needs YOLOX on PYTHONPATH; runs with mps_shim.py): one fp32 training
    forward/backward of YOLOX-Tiny 416 with a fresh init, on mps and on the
    CPU from the same weights and a synthetic batch; loss and gradients must
    agree (same criteria as smoke_train.py --parity). A wrong kernel trains
    without crashing, so this is the real gate.

Exits non-zero on any failure. Prints one JSON record.

Usage: mps_check.py [--size 4096] [--classes 9] [--no-yolox] [--bench STEPS]
"""
import argparse
import copy
import json
import platform
import sys
import time

import torch


def mb(n):
    return round(n / 2**20, 1)


def bench(fn, sync, reps=10):
    fn(); sync()
    t = time.perf_counter()
    for _ in range(reps):
        fn()
    sync()
    return (time.perf_counter() - t) / reps


def basic(rec, n, g):
    a_cpu = torch.randn(n, n, generator=g)
    b_cpu = torch.randn(n, n, generator=g)
    base = torch.mps.current_allocated_memory()
    a, b = a_cpu.to("mps"), b_cpu.to("mps")
    c = a @ b
    torch.mps.synchronize()
    rec["tensor_device"] = str(c.device)
    assert c.device.type == "mps", c.device
    grown = torch.mps.current_allocated_memory() - base
    rec["memory_allocated_mb"] = mb(grown)
    assert grown >= 3 * n * n * 4, "MPS allocator did not grow"

    ref = a_cpu @ b_cpu
    rel = float((c.cpu() - ref).abs().max() / ref.abs().max())
    rec["matmul_max_rel_err_vs_cpu"] = rel
    assert rel < 1e-2, rel

    bad = 0
    for size in (8, 64, 1000, 3549, 100000):
        for _ in range(20):
            m = torch.rand(size, generator=g) < 0.05
            bad += not torch.equal(m.to("mps").nonzero().cpu(), m.nonzero())
    v = torch.randn(3549, 4, generator=g)
    for _ in range(100):
        m = torch.rand(3549, generator=g) < 0.05
        bad += not torch.equal(v.to("mps")[m.to("mps")].cpu(), v[m])
    rec["nonzero_mask_mismatches"] = "%d of 200" % bad
    assert bad == 0, "torch.nonzero / boolean masks are wrong on MPS: %d of 200" % bad

    tm = bench(lambda: a @ b, torch.mps.synchronize)
    tc = bench(lambda: a_cpu @ b_cpu, lambda: None, reps=3)
    rec["matmul_ms"] = {"mps": round(tm * 1e3, 2), "cpu": round(tc * 1e3, 2)}
    rec["matmul_tflops_mps_fp32"] = round(2 * n**3 / tm / 1e12, 2)

    net = torch.nn.Sequential(torch.nn.Conv2d(3, 32, 3, padding=1), torch.nn.SiLU(),
                              torch.nn.Conv2d(32, 8, 3, padding=1)).to("mps")
    opt = torch.optim.SGD(net.parameters(), lr=0.01, momentum=0.9)
    x = torch.randn(8, 3, 128, 128, device="mps")
    losses = []
    for _ in range(5):
        loss = net(x).pow(2).mean()
        opt.zero_grad()
        loss.backward()
        opt.step()
        losses.append(loss.item())
    assert all(q.device.type == "mps" for q in net.parameters())
    assert all(q.grad is not None and q.grad.device.type == "mps" for q in net.parameters())
    rec["train_step_losses"] = [round(v, 5) for v in losses]
    assert losses[-1] < losses[0], losses


def yolox_tiny(num_classes):
    """YOLOX-Tiny as exps/default/yolox_tiny.py builds it (depth 0.33,
    width 0.375, depthwise False), fresh init as in YOLOX's Exp.get_model."""
    import torch.nn as nn
    from yolox.models import YOLOX, YOLOPAFPN, YOLOXHead

    in_channels = [256, 512, 1024]
    backbone = YOLOPAFPN(0.33, 0.375, in_channels=in_channels, act="silu")
    head = YOLOXHead(num_classes, 0.375, in_channels=in_channels, act="silu")
    model = YOLOX(backbone, head)
    for m in model.modules():
        if isinstance(m, nn.BatchNorm2d):
            m.eps, m.momentum = 1e-3, 0.03
    model.head.initialize_biases(1e-2)
    return model


def synthetic_batch(g, num_classes, batch=4, size=416, max_obj=120):
    """Images in YOLOX's training range (0..255, BGR order irrelevant here)
    and a target tensor [B, max_obj, 5] = (cls, cx, cy, w, h) in pixels,
    1-6 boxes per image, zero rows padding the rest (YOLOX's format)."""
    imgs = torch.rand(batch, 3, size, size, generator=g) * 255
    t = torch.zeros(batch, max_obj, 5)
    for i in range(batch):
        k = int(torch.randint(1, 7, (1,), generator=g))
        wh = torch.rand(k, 2, generator=g) * 150 + 16
        c = torch.rand(k, 2, generator=g) * (size - wh) + wh / 2
        t[i, :k, 0] = torch.randint(0, num_classes, (k,), generator=g).float()
        t[i, :k, 1:3] = c
        t[i, :k, 3:5] = wh
    return imgs, t


def yolox_parity(rec, num_classes, g, use_l1=False, key="yolox_tiny_parity"):
    import mps_shim  # YOLOX's Tensor.type("torch.mps.FloatTensor") calls
    rec["mps_shim_installed"] = mps_shim.install()
    torch.manual_seed(0)
    model = yolox_tiny(num_classes)
    # use_l1: YOLOX's last no-augmentation epochs add an L1 loss on the raw
    # box outputs (head.use_l1, reg_output.view/permute/reshape/clone). An
    # animals7 run diverged right where it is switched on (epoch 135,
    # 2026-12-05), so this path gets its own parity check.
    model.head.use_l1 = use_l1
    inps, targets = synthetic_batch(g, num_classes)
    res = {}
    for d in ("mps", "cpu"):
        m = copy.deepcopy(model).to(d).train()
        t0 = time.perf_counter()
        o = m(inps.to(d), targets.to(d))
        o["total_loss"].backward()
        if d == "mps":
            torch.mps.synchronize()
        dt = time.perf_counter() - t0
        res[d] = ({k: v.item() for k, v in o.items() if torch.is_tensor(v)},
                  torch.cat([p.grad.detach().cpu().double().flatten()
                             for p in m.parameters() if p.grad is not None]), dt)
    (lm, gm, tm), (lc, gc, tc) = res["mps"], res["cpu"]
    p = {"loss_mps": lm, "loss_cpu": lc,
         "total_loss_rel_diff": abs(lm["total_loss"] - lc["total_loss"]) / abs(lc["total_loss"]),
         "grad_cosine": float(torch.nn.functional.cosine_similarity(gm, gc, dim=0)),
         "grad_rel_norm_diff": float((gm - gc).norm() / gc.norm()),
         "step_s": {"mps": round(tm, 2), "cpu": round(tc, 2)}}
    p["ok"] = p["total_loss_rel_diff"] < 1e-3 and p["grad_cosine"] > 0.999
    rec[key] = p
    return model, inps, targets


def yolox_bench(rec, model, inps, targets, steps, warmup=3):
    """Seconds per fp32 training step (forward, backward, SGD) after warmup,
    on mps and cpu, batch and size of synthetic_batch. The first MPS steps
    compile kernels; parity's single step says nothing about speed."""
    out = {}
    for d in ("mps", "cpu"):
        m = copy.deepcopy(model).to(d).train()
        opt = torch.optim.SGD(m.parameters(), lr=1e-4, momentum=0.9)
        x, t = inps.to(d), targets.to(d)
        sync = torch.mps.synchronize if d == "mps" else (lambda: None)

        def step():
            opt.zero_grad()
            m(x, t)["total_loss"].backward()
            opt.step()
        for _ in range(warmup):
            step()
        sync()
        t0 = time.perf_counter()
        for _ in range(steps):
            step()
        sync()
        out[d] = round((time.perf_counter() - t0) / steps, 3)
    out["speedup_mps_over_cpu"] = round(out["cpu"] / out["mps"], 2)
    out["batch"], out["size"], out["steps"], out["warmup"] = inps.shape[0], inps.shape[-1], steps, warmup
    rec["yolox_tiny_step_s"] = out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--size", type=int, default=4096)
    ap.add_argument("--classes", type=int, default=9)
    ap.add_argument("--no-yolox", action="store_true")
    ap.add_argument("--bench", type=int, default=0, metavar="STEPS",
                    help="also time STEPS YOLOX-Tiny training steps on mps and cpu")
    args = ap.parse_args()

    rec = {"python": sys.version.split()[0], "platform": platform.platform(), "torch": torch.__version__,
           "mps_built": torch.backends.mps.is_built(), "mps_available": torch.backends.mps.is_available()}
    if not rec["mps_available"]:
        print(json.dumps(rec, indent=1))
        raise SystemExit("MPS is not available")
    g = torch.Generator().manual_seed(0)
    try:
        basic(rec, args.size, g)
        if not args.no_yolox:
            model, inps, targets = yolox_parity(rec, args.classes, g)
            yolox_parity(rec, args.classes, torch.Generator().manual_seed(1), use_l1=True,
                         key="yolox_tiny_parity_l1")
            bad = [k for k in ("yolox_tiny_parity", "yolox_tiny_parity_l1") if not rec[k]["ok"]]
            assert not bad, "YOLOX-Tiny on MPS does not compute what the CPU computes: %s" % bad
            if args.bench:
                yolox_bench(rec, model, inps, targets, args.bench)
        rec["ok"] = True
    finally:
        print(json.dumps(rec, indent=1))


if __name__ == "__main__":
    main()
