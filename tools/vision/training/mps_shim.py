"""Run unpatched YOLOX on Apple's MPS device.

YOLOX casts with type strings taken from a live tensor, e.g.
`grid.type(xin[0].type())` (yolo_head.py get_output_and_grid and
decode_outputs) and `(tl < br).type(tl.type())` (losses.py IOUloss,
utils/boxes.py bboxes_iou). On CUDA that string is "torch.cuda.FloatTensor"
and Tensor.type() both casts and moves; on MPS it is "torch.mps.FloatTensor",
which Tensor.type() refuses ("invalid type"). run_record.py refuses a
modified YOLOX tree, so YOLOX stays unpatched (as with guard_autocast_off in
smoke_train.py): install() makes Tensor.type() accept the MPS strings and do
what the CUDA path does - cast to the dtype AND move to the mps device.
Every other call goes to the original Tensor.type unchanged.

Label assignment on the CPU (cpu_assignment): YOLOX's SimOTA works per
image on tensors whose shapes change with every image (number of boxes,
number of candidate anchors). On torch 2.1.2 MPS every new shape builds and
keeps a new MPS graph: the 2026-12-03 animals7 run grew to 40 GB (18 GB of
swap) in 224 iterations and slowed from ~3 s to 30-75 s per iteration, the
process at 15 % CPU and 4 % GPU. YOLOX has a CPU mode for this function
(its CUDA out-of-memory fallback, mode="cpu"); on MPS it is used for every
image. The assignment runs under torch.no_grad() and is the same arithmetic
(fp32) on the CPU, which smoke_train --parity checks against. Its ".cuda()"
calls are pointed at mps for the duration of the call, and its per-call
"Using CPU" print is swallowed.

Losses on the CPU (cpu_losses): moving only the assignment was not enough.
With it the same run went to ~0.9 s per iteration, but the MPS driver
memory still grew by ~65 MB per iteration (4.4 -> 12.4 GB in 128
iterations; live tensors stayed at 150-270 MB, PyTorch's own OOM message
counted 7.7 GB of "other allocations"): the losses after the assignment are
also computed on shapes that change with every batch (the number of matched
anchors). get_losses now runs on the CPU: the head's outputs go to the CPU
(differentiably), the loss values come back to mps, and backward runs
through the network on mps as before. Only fixed-shape work stays on the
GPU (backbone, neck, head; 10 multiscale input sizes).

L1 targets from the decoded boxes (in cpu_losses): in YOLOX's last
no-augmentation epochs (head.use_l1) the L1 loss reads the raw box outputs
from origin_preds, a view/permute/reshape/clone copy of reg_output made in
the head's forward. On torch 2.1.2 MPS the gradient through that copy is
wrong: mps_check.py parity with use_l1 gave the same loss as the CPU but a
gradient cosine of 0.137 (0.9999998 without L1), and the animals7 run
collapsed from mAP50-95 0.608 to 0 in the first L1 epoch (2026-12-05). The
raw values are recomputed on the CPU from the decoded outputs, whose path is
parity-checked: get_output_and_grid makes xy = (raw_xy + grid) * stride and
wh = exp(raw_wh) * stride, so raw_xy = xy / stride - grid and
raw_wh = log(wh / stride). Same values, gradient through the checked path.

install() is idempotent and a no-op where MPS is not available.
"""
import contextlib
import io

import torch

_MPS_TYPES = {
    "torch.mps.FloatTensor": torch.float32,
    "torch.mps.HalfTensor": torch.float16,
    "torch.mps.BFloat16Tensor": torch.bfloat16,
    "torch.mps.LongTensor": torch.int64,
    "torch.mps.IntTensor": torch.int32,
    "torch.mps.ShortTensor": torch.int16,
    "torch.mps.CharTensor": torch.int8,
    "torch.mps.ByteTensor": torch.uint8,
    "torch.mps.BoolTensor": torch.bool,
}

_orig_type = torch.Tensor.type


def _type(self, dtype=None, non_blocking=False, **kwargs):
    if isinstance(dtype, str) and dtype in _MPS_TYPES:
        return self.to(device="mps", dtype=_MPS_TYPES[dtype], non_blocking=non_blocking)
    return _orig_type(self, dtype, non_blocking, **kwargs)


def _to_mps(t, *args, **kwargs):
    return t.to("mps")


def cpu_assignment():
    """Run YOLOXHead.get_assignments in YOLOX's CPU mode for MPS tensors."""
    from yolox.models.yolo_head import YOLOXHead
    orig = YOLOXHead.get_assignments
    if getattr(orig, "_doors_cpu_assignment", False):
        return
    names = ("batch_idx", "num_gt", "gt_bboxes_per_image", "gt_classes", "bboxes_preds_per_image",
             "expanded_strides", "x_shifts", "y_shifts", "cls_preds", "obj_preds")

    def get_assignments(self, *args, **kwargs):
        a = dict(zip(names, args), **kwargs)
        if a["gt_bboxes_per_image"].device.type != "mps":
            return orig(self, *args, **kwargs)
        a.pop("mode", None)
        b = a["batch_idx"]
        # only this image's predictions to the CPU; get_assignments reads
        # cls_preds[batch_idx] / obj_preds[batch_idx]
        a["cls_preds"] = {b: a["cls_preds"][b].detach().cpu()}
        a["obj_preds"] = {b: a["obj_preds"][b].detach().cpu()}
        saved = torch.Tensor.cuda
        torch.Tensor.cuda = _to_mps
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return orig(self, mode="cpu", **a)
        finally:
            torch.Tensor.cuda = saved

    get_assignments._doors_cpu_assignment = True
    YOLOXHead.get_assignments = get_assignments


def raw_box_outputs(outputs, x_shifts, y_shifts, expanded_strides):
    """[batch, anchors, 4] raw box outputs (YOLOX's origin_preds, all levels)
    from the decoded outputs; inverse of YOLOXHead.get_output_and_grid."""
    gx = torch.cat(x_shifts, 1)
    gy = torch.cat(y_shifts, 1)
    s = torch.cat(expanded_strides, 1)
    b = outputs[:, :, :4]
    return torch.stack([b[..., 0] / s - gx, b[..., 1] / s - gy,
                        torch.log(b[..., 2] / s), torch.log(b[..., 3] / s)], dim=-1)


def cpu_losses():
    """Run YOLOXHead.get_losses on the CPU for MPS outputs; return to mps."""
    from yolox.models.yolo_head import YOLOXHead
    orig = YOLOXHead.get_losses
    if getattr(orig, "_doors_cpu_losses", False):
        return

    def get_losses(self, imgs, x_shifts, y_shifts, expanded_strides, labels, outputs, origin_preds, dtype):
        if outputs.device.type != "mps":
            return orig(self, imgs, x_shifts, y_shifts, expanded_strides, labels, outputs, origin_preds, dtype)
        cpu = lambda ts: [t.cpu() for t in ts]  # noqa: E731
        xs, ys, st, out = cpu(x_shifts), cpu(y_shifts), cpu(expanded_strides), outputs.cpu()
        if self.use_l1:
            origin_preds = [raw_box_outputs(out, xs, ys, st)]
        else:
            origin_preds = cpu(origin_preds)
        # imgs is not used by get_losses; it stays where it is
        res = orig(self, imgs, xs, ys, st, labels.cpu(), out, origin_preds, dtype)
        return tuple(r.to("mps") if torch.is_tensor(r) else r for r in res)

    get_losses._doors_cpu_losses = True
    YOLOXHead.get_losses = get_losses


def install(assignment_on_cpu=True, losses_on_cpu=True):
    if not torch.backends.mps.is_available():
        return False
    if torch.Tensor.type is not _type:
        torch.Tensor.type = _type
    if assignment_on_cpu:
        cpu_assignment()
    if losses_on_cpu:
        cpu_losses()
    return True
