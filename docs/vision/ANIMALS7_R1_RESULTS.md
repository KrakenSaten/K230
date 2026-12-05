# animals7 R1: an animal detector trained on an Apple Silicon Mac

Status: **research result, not integrated.** The model is trained, exported
and compiled to a kmodel; it has **not** run on a T-Display K230 yet, and
DOORS' decoder cannot read it yet (see "Not done").

## What

YOLOX-Tiny 416 trained from scratch (no pretrained weights, as R0) on seven
DOORS classes of its own, not COCO-80 indices:

    cat, dog, deer, hare, fox, bird, squirrel

Persons are background, not a class. Hedgehog was dropped (3 usable images
in all sources). Owner decisions of 2026-12-03, recorded in
`tools/vision/training/data/class_sets.py`.

## Data (`build_animal_dataset.py`, seed 20261004)

Sources: COCO 2017 (licence tier `allow`), Open Images V7 (CC BY 2.0, the
Traffic provenance rules), and the LILA camera-trap sets ENA24-detection and
Caltech Camera Traps (CDLA-Permissive-1.0, accepted by the owner
2026-12-03). Camera traps are split by camera location. Per-class caps:
3000 per source/split, camera traps 1500.

| Split | Images | Boxes | Negatives | cat | dog | deer | hare | fox | bird | squirrel |
|---|---|---|---|---|---|---|---|---|---|---|
| train | 26,752 | 34,061 | 2,617 | 5,111 | 6,640 | 3,516 | 2,199 | 1,361 | 11,662 | 3,361 |
| val | 3,272 | 4,264 | 17 | 302 | 1,512 | 275 | 225 | 85 | 1,749 | 60 |
| test | 9,459 | 11,570 | 36 | 950 | 3,592 | 1,692 | 271 | 252 | 4,564 | 152 |

The dataset's `ATTRIBUTION.tsv` (training images, licence and author per
image) is published with the model files.

## Training (VERIFIED on a MacBook Pro M3, 18 GB, torch 2.1.2, MPS)

150 epochs, batch 16, multiscale 320-640, the R0 schedule otherwise
(`exps/yolox_tiny_animals_416.py`, `run_animals.sh`). ~11 min per epoch,
~40 img/s. Three torch 2.1.2 MPS problems were found and worked around in
`mps_shim.py` without changing YOLOX (its tree stays clean for run_record):

1. `Tensor.type("torch.mps.FloatTensor")` is refused: the string is mapped
   to a cast + move, as on CUDA.
2. Unbounded MPS memory growth (40 GB, 18 GB swap) from the per-image
   shapes of SimOTA and the losses: label assignment and losses run on the
   CPU; the network, forward and backward, stays on MPS.
3. Wrong gradients through the L1 path of the last 15 epochs
   (`head.use_l1`): `mps_check.py` parity gave the CPU's loss but a gradient
   cosine of 0.137; the first run collapsed from mAP50-95 0.608 to 0 at
   epoch 135. The raw box outputs are recomputed from the decoded outputs
   (parity-checked path); cosine 0.99999999 after the fix. The run was
   resumed from epoch 130.

`mps_check.py` checks matmul, nonzero/masks and a YOLOX-Tiny training step
against the CPU, with and without L1; `smoke_train.py --parity` too.

## Results

Validation (best epoch 145, `best_ckpt.pth`): mAP50-95 **0.668**, mAP50
0.854, precision 0.879, recall 0.800 (at score 0.35, IoU 0.5).

Test split, used once (`finish_animals.sh`, plain COCOeval):

| Subset | Images | mAP50-95 | mAP50 | Precision | Recall |
|---|---|---|---|---|---|
| all | 9,459 | **0.616** | **0.800** | 0.843 | 0.815 |
| photos (COCO + Open Images) | 6,993 | 0.701 | 0.866 | 0.896 | 0.849 |
| camera traps (fixed cameras, dusk, night/IR) | 2,466 | 0.462 | 0.672 | 0.674 | 0.698 |

AP50-95 per class (all / camera traps / photos): cat 0.74 / 0.39 / 0.79,
dog 0.79 / 0.62 / 0.80, deer 0.54 / 0.53 / 0.63, hare 0.55 / 0.31 / 0.74,
fox 0.57 / 0.53 / 0.65, bird 0.60 / 0.44 / 0.61, squirrel 0.53 / 0.41 / 0.68.

Caveat: plain COCOeval counts unboxed animals in Open Images pictures as
false positives (Open Images boxes verified classes only); the photo numbers
are a lower bound in that respect. The camera-trap subset is the closest to
a fixed camera at a window and the weakest; cat and hare there are the gap.

## Export and kmodel (VERIFIED in the nncase simulator)

- ONNX: native layout `[1, 4 + 7, 3549]` (box centre/size in input pixels,
  then 7 scores = obj * cls), opset 11, only ops of the proven upstream
  graph; max abs diff vs PyTorch 5.5e-4.
- kmodel: nncase 2.11.0 / nncase-kpu 2.11.0 (the DOORS runtime's), a16/w8,
  u8 RGB letterbox input, 5,862,928 bytes; compiled twice, identical. Simulator vs float on 5 validation pictures:
  box cosine >= 0.9998, max score error <= 0.023 (only one of the five has
  an animal: a thin check).

## Files (GitHub release `animals7-r1`, not in git)

| File | sha256 |
|---|---|
| model.kmodel | `8cc8a3a99c3382506beafb7c476c26525a6fc970eacac2136d3eaae892187a5a` |
| model.onnx | `33463d0eb0383f81d09c1326b5cb3e6a021abeecfd1c2474c8491bd63261e6bd` |
| best_ckpt.pth (epoch 145) | `14ae268881dd29e1225234df8dc9578eb1ef846d4e150ba01f11613592f2b347` |
| ATTRIBUTION.tsv | `086fe2b10782cf3aa6def63e09c2162a0a6cad604def50dd779f532849ec4284` |

Also attached: `model.kmodel.json` and `model.onnx.json` (compile and
export records), `test_summary.json`, the dataset `manifest.json`, and the
training records `run.json` and `epochs.jsonl`.

## Not done

- KPU latency on the device (R0's YOLOX-Tiny 416 a16 ran at 53 ms; same
  architecture and ops here, so expected similar: ASSUMED).
- DOORS' decoder (`core/pocketvision`) reads the COCO-80 layout
  `[1, 84, rows]` only and would refuse `[1, 11, rows]`; it needs the
  model's class count and labels. `decoder_check` likewise.
- No on-device or through-a-window test.
