# Model licences

Doors' own code is Apache-2.0 (LICENSE). **No machine learning model is
covered by that licence.** Vision's code - the decoders, tracker, counter,
OCR and face pipelines in `core/pocketvision`, the helper `tools/vision`, the
app `apps/vision` and the DeskBuddy bridge `apps/deskbuddy_vision` - contains
no model data and is Apache-2.0 independently of the models it runs.

This file lists every model Doors uses, can use, or has looked at, with what
is known about its terms. The full audit is
docs/licensing/APACHE_2_READINESS.md §4. Audited 2026-10-01 at origin/master
`426b1d8`.

No model file is committed to this repository. From Doors 0.3.6 the
`pocketos` Buildroot package installs **one** model, the project's own R0
detector (an experimental beta, below), from a build input kept outside git
and checked against `tools/vision/r0-model.sha256`. From 0.3.5 on it installs
no other: `yolov8n.kmodel`, which images up to 0.3.0 carried for internal
use, is not in the image, and the package refuses any of the SDK's
Ultralytics YOLO kmodels, and the upstream YOLOX-Tiny file of the bench A/B,
anywhere in the target, by name and by hash (`pocketos.mk`,
`tools/vision/refused-models.sha256`). No vendor model is in the image either
(0.3.5 turned their packages off).

## Status values

| Status | Meaning |
| --- | --- |
| REDISTRIBUTABLE | Terms established from a primary source and they allow redistribution in a public image. |
| EXTERNAL ONLY | Doors can use it if the user supplies it; it is neither committed nor installed by Doors. |
| UNKNOWN - DO NOT REDISTRIBUTE | No licence statement from the publisher, or terms that are not settled for public redistribution. |
| NOT USED / REFERENCE ONLY | Looked at, not used by any Doors feature. |
| OWNER-LICENSED - THIRD-PARTY QUESTIONS OPEN | The project's own model, distributed under the licence the owner chose for it (its row). That choice covers the Doors project's own rights in the model. It does not settle anyone else's rights in what the model was made from: the row and "R0: the licence decision" below list those, each as a concrete condition or as an unresolved interpretation. |

## Matrix

| Model file (on the unit) | Feature | Origin | Author / provider | Licence | Redistribution / commercial use / modification | Attribution | Committed | In the Doors image | Status |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `/usr/share/doors/vision/det-r0-traffic6-yolox-tiny-416.kmodel` (5,894,104 B, sha256 `94a20ac0…d268`, pinned in `tools/vision/r0-model.sha256`) | DETECT, TRACK, TRAFFIC: Vision's detector from 0.3.6, selected on a fresh installation and named "R0 · Beta". Not DeskBuddy: its provider runs `pos-vision`'s default, `yolov8n.kmodel` (docs/apps/VISION.md) | R0: YOLOX-Tiny 416 trained by the Doors project on the `traffic6_r0` dataset, 300 epochs (2026-10-06 to 10-09) **from no pretrained weights** (`run.json`: `"pretrained_weights": null`; YOLOX's released checkpoints and ImageNet backbones excluded), checkpoint `best_ckpt.pth` epoch 299 (`a501b84c…5d6f`), ONNX `48722fb6…ab9c`, compiled with nncase 2.11.0 and Canaan's `nncase-kpu` 2.11.0 compiler plug-in (Apache-2.0 on PyPI). Records: docs/vision/R0_TRAFFIC6_RESULTS.md, DATASET_TRAFFIC6_R0.md, DATASET_PROVENANCE.md on `research/yolox-traffic-training` (`c710dee`) | the Doors project | **The weights: Apache-2.0** (owner decision, 2026-10-09; "R0: the licence decision" below). What it was made from: YOLOX code Apache-2.0 (`yolox` notice); COCO 2017 and Open Images V7 annotations CC BY 4.0; 48,277 Flickr images under CC BY 2.0 (47,876) or "No known copyright restrictions" (401), per image, uploader-asserted; NC, ND and BY-SA images excluded | Apache-2.0 for the weights; no documented third-party condition found that forbids it. Third-party rights are not settled by that choice: attribution is owed under CC BY if the weights are an adaptation (U1, unresolved), and the per-image list cannot name the photographers of the 10,408 COCO images (concrete gap under CC BY 2.0 section 4(b), if U1 applies); see below | THIRD_PARTY_NOTICES.txt `yolox` and `r0-training-data` (in the image); the per-image list `ATTRIBUTION.tsv` (sha256 `2bc99bc8b2098a4f628fa8f3d0c08af5252a0d4cbdfb1eddaad9f9062e594c3e`, 7,742,997 B) as an asset of the GitHub release that carries the model | No (a build input outside git; `apply_to_sdk.sh` takes it from `POCKETOS_VISION_R0_KMODEL`) | **Yes, from 0.3.6** (release candidate) | **OWNER-LICENSED - THIRD-PARTY QUESTIONS OPEN** |
| `/usr/share/doors/vision/yolov8n.kmodel` (3,495,296 B, sha256 `0b4bcdd3…2004a09`, pinned in `tools/vision/yolov8n.kmodel.sha256` for the bench tool `install-model.sh`) | DETECT, TRACK, TRAFFIC (with TRACK's count line); DeskBuddy's provider (DETECT) | K230 Linux SDK `buildroot-overlay/package/yolo/utils/yolov8n.kmodel` at `22d02c6` | Ultralytics (YOLOv8n weights); compiled for nncase 2.11 by Canaan (conversion not published) | The SDK states **no licence for the file**. Ultralytics publishes YOLOv8 and its weights under **AGPL-3.0**, with a commercial licence as the alternative | Under AGPL-3.0: allowed, with AGPL source obligations that cannot be fully met here (the exact weights and conversion settings are unpublished) | none shipped (its notice left the image with it) | No | **No, from 0.3.5** (images up to 0.3.0 carried it, internal images only, owner 2026-09-28); refused by `pocketos.mk`. Without it Vision offers COLOR, EDGE and LINE TRACE and says why the rest is off | **UNKNOWN - DO NOT REDISTRIBUTE** (docs/LICENSING.md item 10); replaced in Vision by the Doors-trained R0 (0.3.6) |
| `/usr/share/doors/vision/face_det.kmodel` | FACE; RECOGNIZE's detector; DeskBuddy's provider (FACE, RECOGNIZE) | The vendor's `face_detection_320.kmodel` (584,576 B): SDK `face_detect` / `ai_demo`; also in the canmv_rt tree and the launcher's `models/` | Canaan demo; the demo's README names RetinaFace on a 0.25 MobileNet | **None stated** | Unknown | Unknown | No | Not by Doors. The vendor's copy was in the image at `/root/app/face_detect/` up to 0.3.0; **not from 0.3.5** (`face_detect` off) | **UNKNOWN - DO NOT REDISTRIBUTE**; for Doors: EXTERNAL ONLY |
| `/usr/share/doors/vision/text_det.kmodel` | READ (text detector) | canmv_k230 `src/rtsmart/libs/kmodel/ai_poc/kmodel/ocr_det.kmodel` (2,958,504 B, sha256 `b8a71660…7b79fc`) | Canaan (canmv examples) | **None stated** for the file. The LILYGO canmv_rt README's header comment says "@License: GPL 3.0" for that repository; nothing ties it to the model | Unknown | Unknown | No | No | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY |
| `/usr/share/doors/vision/text_rec.kmodel` | READ (text recogniser) | same tree, `ocr_rec_int16.kmodel` (13,008,216 B, sha256 `7a307f86…aa8648c`) | Canaan | **None stated** | Unknown | Unknown | No | No | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY |
| `/usr/share/doors/vision/text_dict.txt` | READ (recogniser alphabet, 6,549 entries) | same tree, `ai_poc/utils/dict_ocr.txt` (32,521 B, sha256 `8288453b…a74c8fb`) | Canaan; upstream origin not stated | **None stated** | Unknown | Unknown | No | No | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY |
| `/usr/share/doors/vision/face_embed.kmodel` | RECOGNIZE (face embedding); DeskBuddy's provider (owner recognised) | same tree, `face_recognition.kmodel` (46,333,280 B, sha256 `2409a30f…78218472`) | Canaan; source weights not stated | **None stated** | Unknown | Unknown | No | No | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY |
| `/usr/share/doors/vision/det-upstream-yolox-tiny-416.kmodel` (sha256 `8c304651…e354`, pinned for the hand install in `tools/vision/general-80-model.sha256`) | **GENERAL 80** on screen (from feat/vision-general-colour-line; "UPSTREAM" before): Vision's 80-class detector, a choice under MODEL when a unit has it (docs/apps/VISION.md, "GENERAL 80") | upstream YOLOX-Tiny 416 (`yolox_tiny.pth`, release 0.1.1rc0, 40,755,013 B, sha256 `9de513de…aee8f0`, re-downloaded and matched 2026-10-26) compiled for the 2026-10-04 detector evaluation | Megvii (weights) | Code: Apache-2.0. Weights: **none stated** for the released checkpoints (rechecked 2026-10-27: no statement in the release, README, model zoo or `LICENSE`; YOLOX issue #1865 and its two user comments have no maintainer answer). See "GENERAL 80: the weight terms" below | Unknown | Unknown | No | **No**: refused by hash in the target (`tools/vision/refused-models.sha256`) | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY. Weight licensing and redistribution permission remain unresolved ("GENERAL 80: the weight terms" below); the status is the project's precaution meanwhile, not a finding that redistribution is prohibited. Bench units get it by hand (`install-model.sh --general`), which does not resolve the question |
| `/usr/share/doors/vision/det-general365-ppyoloe-s-320.kmodel` (sha256 `0346b40c…96fd`, pinned for the hand install in `tools/vision/general-365-model.sha256`) | **GENERAL 365** on screen: Vision's optional Objects365 detector, a third choice under MODEL when a unit has it (docs/apps/VISION.md, "GENERAL 365") | PaddleDetection PP-YOLOE+ s Objects365 (`ppyoloe_crn_s_obj365_pretrained.pdparams`, 39,363,639 B, sha256 `a0b3edcf…0ff7`), exported at 320 and compiled a8w8 with nncase 2.11.0 in the 2026-11-13 research (outside git, `vision-model-research/REPORT.md`) | Baidu / PaddlePaddle (weights); Objects365 team (data) | Code: Apache-2.0. Weights: **none stated**. Objects365: no licence stated (citation request only); backbone initialised from an ImageNet model | Unknown | Unknown | No | **No**: refused by name in verify_image.sh and by hash in the target (`tools/vision/refused-models.sha256`) | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY. Bench units get it by hand (`install-model.sh --general365`), which does not resolve the question |
| `/usr/share/doors/vision/det-animals7-yolox-tiny-416.kmodel` (5,862,928 B, sha256 `8cc8a3a9…187a5a`, pinned for the hand install in `tools/vision/animals7-model.sha256`; its class names beside it in `det-animals7-yolox-tiny-416.labels`) | **ANIMALS 7** on screen: Vision's optional animal detector (cat, dog, deer, hare, fox, bird, squirrel), a fourth choice under MODEL when a unit has it (docs/apps/VISION.md, "ANIMALS 7") | The project's own YOLOX-Tiny 416 trained from scratch (animals7 R1, GitHub pre-release `animals7-r1`; docs/vision/ANIMALS7_R1_RESULTS.md on research/animals7-mac), compiled a16/w8 with nncase 2.11.0 | The Doors project (training); COCO 2017, Open Images V7, LILA ENA24-detection and Caltech Camera Traps (data) | Weights: **no licence chosen yet** by the owner. Data: COCO 2017 (the `allow` tier of DATASET_PROVENANCE.md), Open Images V7 images CC BY 2.0 (per-image attribution: `ATTRIBUTION.tsv` with the release), the LILA sets CDLA-Permissive-1.0 (accepted by the owner 2026-12-03) | Not settled | `ATTRIBUTION.tsv` (release asset) | No | **No**: refused by name in verify_image.sh and by hash in the target (`tools/vision/refused-models.sha256`) | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY until the owner decides its licence and how an image would carry the attribution. Bench units get it by hand (`install-model.sh --animals7`) |
| `/usr/share/doors/vision/seg_pp_liteseg_t.kmodel` (no hash pinned; no copy recorded on the build host) | **SEGMENT** (ROAD): Vision's semantic segmentation mode, offered only when the file is on the unit (docs/apps/VISION.md, "SEGMENT and INSTANCES") | PaddleSeg PP-LiteSeg-T (STDC1) trained on Cityscapes, 19 classes, compiled for nncase 2.11 without its last upsampling (outside git) | Baidu / PaddlePaddle (weights); Cityscapes team (data) | Code: Apache-2.0. Weights: **none stated** for the file. Cityscapes: non-commercial terms | Not settled | Unknown | No | **No**: the package installs no such file; refused by name in verify_image.sh | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY. Bench units get it by hand |
| `/usr/share/doors/vision/inst_yolov8n_seg.kmodel` (no hash pinned; no copy recorded on the build host) | **INSTANCES** (GENERAL): Vision's instance segmentation mode, offered only when the file is on the unit (docs/apps/VISION.md, "SEGMENT and INSTANCES") | Ultralytics YOLOv8n-seg at 320, 80 COCO classes, compiled for nncase 2.11 (outside git) | Ultralytics (weights) | Derived from AGPL-3.0 work (Ultralytics YOLOv8), as `yolov8n.kmodel` above | Not compatible with an Apache-2.0 image | Unknown | No | **No**: the package installs no such file; refused by name in verify_image.sh | **UNKNOWN - DO NOT REDISTRIBUTE**; EXTERNAL ONLY. Bench units get it by hand |
| `xiaozhi_kws.kmodel` (369,560 B) | none (the vendor launcher's keyword spotter) | LILYGO `k230_phone_ui` package | LILYGO / unknown | **None stated** (the LILYGO repository has no licence) | Unknown | Unknown | No | No: the launcher package is purged from the image (chore/remove-vendor-launcher, PR #47) | NOT USED by Doors |
| `test.kmodel` (2,286,808 B) | none (the vendor `ai2d_kpu` test) | SDK `ai2d_kpu` package | Canaan | **None stated** | Unknown | Unknown | No | No, from 0.3.5 (`ai2d_kpu` off); up to 0.3.0 through `BR2_PACKAGE_AI2D_KPU=y` | NOT USED by Doors; as image content **UNKNOWN - DO NOT REDISTRIBUTE** (vendor material, B6/B7) |
| `ocr_rec.kmodel`, `ocr_det_int16.kmodel`, `door_lock/mbface.kmodel`, `yolov5n`, `yolo11n`, `yolo26n`, the self-learning `recognition.kmodel` / `embedding.kmodel` | none | SDK and canmv trees | various | not established | - | - | No | No | NOT USED / REFERENCE ONLY |

## R0: the licence decision

**Decision (owner, 2026-10-09):** the Doors project distributes the R0 model
weights (`det-r0-traffic6-yolox-tiny-416.kmodel`) under the **Apache License
2.0**, the licence of Doors' own code (LICENSE). The third-party notices and
the attribution stay as they are: THIRD_PARTY_NOTICES.txt (`yolox`,
`r0-training-data`) in the image, and the per-image list beside the release.

**Publication (owner, 2026-10-09):** the owner decided to publish Doors
0.3.6 with R0 under Apache-2.0, accepting the residual uncertainties below,
including the COCO attribution gap. That is a publication decision, not
proof that third-party rights are resolved.

**Attribution list.** `ATTRIBUTION.tsv` of the `traffic6_r0` dataset, sha256
`2bc99bc8b2098a4f628fa8f3d0c08af5252a0d4cbdfb1eddaad9f9062e594c3e`, 7,742,997
bytes, 42,888 rows (10,408 COCO, 32,480 Open Images) under a three-line
header naming the annotation licensors. It is published as an asset of the
GitHub release that carries R0 (from v0.3.6), with its checksum in that
release's SHA256SUMS. It is not in the image or in this repository.

**Checked against the provenance review** (docs/vision/DATASET_PROVENANCE.md
on `research/yolox-traffic-training`; no new research). Evidence classes as
in AGENTS.md.

| Input | Documented condition | Conflict with Apache-2.0 for the weights? |
| --- | --- | --- |
| YOLOX code at `6ddff48` (training, export) | Apache-2.0; keep its licence and notices (VERIFIED, licence text at the pin) | None: same licence; no YOLOX code is in the weights or the image |
| YOLOX released checkpoints, ImageNet backbones | not used: R0 was trained from no pretrained weights (`run.json` `"pretrained_weights": null`, VERIFIED) | None: not an input |
| COCO 2017 and Open Images V7 annotations | CC BY 4.0: credit the licensor, link the licence, say what was changed (VERIFIED, both publishers' terms) | **None found.** CC BY 4.0 places no condition on the licence of something made from the material beyond attribution and not stopping recipients from complying; Apache-2.0 does neither. Whether the weights are made from the annotations in the licence's sense is U1 (below); the credit is given either way (`r0-training-data`) |
| Flickr images under CC BY 2.0 (47,876 in the dataset; 42,550 training rows) | section 4(a), "You may not sublicense the Work", and the other 4(a) terms bind the **images themselves**; section 4(b) asks, for the Work "or any Derivative Works", credit "by conveying the name ... of the Original Author if supplied", and the URI the licensor names where reasonably practicable (VERIFIED, creativecommons.org/licenses/by/2.0/legalcode, read 2026-10-09) | **No conflict:** no image is distributed, so section 4(a) has nothing to attach to; Apache-2.0 does not stop the credit 4(b) asks for. **Concrete gap, if U1 applies:** the 10,070 CC BY 2.0 COCO rows carry no author name and only the static image URL (COCO records neither, U3); the Open Images rows carry author, profile and photo page |
| "No known copyright restrictions" (Flickr Commons; 401 in the dataset, 338 training rows) | a statement by the institution, not a licence (U4, DOCUMENTED) | None: no condition is stated; whether the statement is right is the residual risk the policy accepted |
| COCO's images clause | images "must abide by the Flickr Terms of Use"; users "accept full responsibility" (VERIFIED, COCO terms) | **Unresolved interpretation, not a found restriction:** the provenance review did not read Flickr's Terms of Use for a condition on models trained from the photos, and none is cited |
| Excluded data (NC, ND, BY-SA, BDD100K, KITTI, Cityscapes and others) | not used (dataset gate E, VERIFIED) | None: not inputs |
| Compiler: nncase 2.11.0 and Canaan's `nncase-kpu` plug-in | Apache-2.0 on PyPI (DOCUMENTED, THIRD_PARTY_LICENSES.md) | None found |

**Unresolved interpretations** (the decision above does not resolve them):
- U1: whether trained weights are an adaptation or derivative of the
  training pictures and annotations at all (unsettled in EU and US law).
  It decides whether the CC BY attribution duties apply to the weights.
- U2, U6, U10: the per-image licence labels are the uploaders' own; COCO and
  Google warrant nothing; 8 of 78 (COCO) and 3 of 84 (Open Images) sampled
  still-visible photos carry a stricter Flickr licence today.
- U4: "No known copyright restrictions" is a statement, not a licence.
- U11: the Open Images files are re-encoded mirror copies.
- COCO's pointer to Flickr's Terms of Use (above).
- People appear in the training pictures; no licence above addresses
  personal or image rights of the people shown.

**Concrete gap, owner to accept or close:** if U1 makes the weights a
Derivative Work of the CC BY 2.0 COCO pictures, section 4(b) asks for the
photographer's name where supplied, and the list has none for 10,070 COCO
images. Closing it needs a per-photo Flickr lookup (provenance open item U3),
not done.

## GENERAL 80: the weight terms (checked 2026-10-27, unresolved)

A bounded evidence check of the upstream YOLOX-Tiny file behind GENERAL 80
(its row above), from primary sources only. It settles where the file came
from; it does not settle the terms of the weights. **Weight licensing and
redistribution permission remain unresolved.** Until the publisher answers,
the row keeps the status UNKNOWN - DO NOT REDISTRIBUTE; EXTERNAL ONLY as a
precaution. That status records the open question; it is not a finding that
redistribution is prohibited.

**Where the checkpoint came from (VERIFIED, GitHub API and download,
2026-10-27).**
- Release `0.1.1rc0` ("0.1.1 pre release",
  https://github.com/Megvii-BaseDetection/YOLOX/releases/tag/0.1.1rc0),
  published 2021-08-18; the tag points at commit `e1052df7`.
- Asset `yolox_tiny.pth`, id 42725014, uploaded 2021-08-18 by the release's
  author account, 40,755,013 bytes:
  https://github.com/Megvii-BaseDetection/YOLOX/releases/download/0.1.1rc0/yolox_tiny.pth
- Downloaded again: sha256
  `9de513de589ac98bb92d3bca53b5af7b9acfa9b0bacb831f7999d0f7afaee8f0`, equal
  to the 2026-10-04 and 2026-10-26 records. GitHub publishes no digest for
  the asset (`digest: null`), so the match is against our own records, not
  against a hash from the publisher. The copy was deleted after the check.
- The README and `docs/model_zoo.md` on `main` link this exact URL in the
  YOLOX-Tiny row of the standard models table.

**Weights: what the publisher says (VERIFIED, read 2026-10-27).**
- Release notes for `0.1.1rc0`: training features, ~1 % higher mAP and a
  breaking preprocessing change. Nothing about a licence, terms or use.
- Release assets: 21 model files (`.pth`, `.onnx`, OpenVINO and ncnn
  archives); no licence or notice file among them.
- README and `docs/model_zoo.md`, at the tag and on `main`: the weights
  column links the files. Neither file mentions a licence anywhere.
- The checkpoint itself: a PyTorch archive with the model, optimizer and
  `start_epoch` keys; no licence, copyright or publisher string in it.
- `LICENSE` (https://github.com/Megvii-BaseDetection/YOLOX/blob/main/LICENSE):
  the Apache License 2.0 text, then "Copyright (c) 2021-2022 Megvii Inc. All
  rights reserved." with the standard Apache-2.0 boilerplate. It names no
  file and does not mention weights, checkpoints or models. Apache-2.0
  defines the licensed "Work" as material made available under the License
  "as indicated by a copyright notice that is included in or attached to the
  work". No such notice is included in the checkpoint or its release
  assets. That is not conclusive either way: the release is part of the
  repository that carries `LICENSE`, and whether that is enough to bring the
  checkpoints under the grant is exactly what only the publisher can say.
- Issue #1865 (https://github.com/Megvii-BaseDetection/YOLOX/issues/1865,
  opened 2026-03-31, open): asks whether the pretrained weights are under
  the repository's Apache-2.0, and about commercial use and redistribution.
  Its two comments (2026-10-14, 2026-10-25) ask the same, the second about
  conversion to ONNX. All three come from users (`author_association:
  NONE`). The 2026-10-14 comment reports that the publicly listed email
  address rejected external senders. There is no maintainer reply.
- Issue #1684 ("Commercial use", 2023, open): its only answer points to
  `LICENSE` and comes from a user, not a maintainer.
- A search of the repository's issues for weight, licence and commercial-use
  questions found no maintainer statement on the weights. The last commit to
  `main` is `6ddff482` (2025-06-08).

**Kept apart.**

| Layer | Terms | Evidence |
| --- | --- | --- |
| YOLOX source code | Apache-2.0, Copyright Megvii Inc. | VERIFIED: `LICENSE` at the tag and on `main` |
| `yolox_tiny.pth` (the weights) | **none stated**. Neither redistribution, commercial use nor derivatives (ONNX, quantized, kmodel) are addressed | VERIFIED absence in the sources listed above. Not inferred from the code licence, and not inferred from the file being downloadable |
| `det-upstream-yolox-tiny-416.kmodel` | whatever terms the checkpoint carries, plus the compiler's (nncase 2.11.0 and `nncase-kpu`, Apache-2.0 on PyPI) | the kmodel is a converted and quantized derivative of the checkpoint (below) |

**Kmodel to checkpoint (DOCUMENTED, not re-verified).**
- Records naming the checkpoint (`9de513de…`) as the input of the 2026-10-04
  evaluation's `yolox_tiny_416_a16` kmodel:
  - docs/vision/R0_UPSTREAM_OI_COMPARISON.md section 1;
  - TRAINING_PLAN_YOLOX_TRAFFIC.md;
  - R0_MEDIUM_MISS_TRAIN_DIAG.md (all on `research/yolox-traffic-training`).
- That kmodel is `det-upstream-yolox-tiny-416.kmodel`, `8c304651…e354`
  (docs/apps/VISION.md; the file on unit A matched the pin on 2026-10-26,
  VERIFIED).
- The compile settings are documented: int16 activations, uint8 weights,
  100-image NoClip calibration.
- Not available for this check:
  - the compile's ONNX hash, calibration list and log, which are in the
    2026-10-04 evaluation archive (WSL `~/work/detector-eval`). The archive
    is not on this build host and is not in git;
  - the conversion environment, which is not installed.
- So the step from checkpoint to kmodel rests on those records; it was not
  rebuilt or re-hashed here.

**Unresolved:**
1. Whether Megvii's Apache-2.0 grant covers the released checkpoints.
2. If not, which terms do, and whether they permit redistribution, commercial
   use and converted or quantized derivatives such as the kmodel.
3. Which notices a redistribution would need.
Only the publisher can answer these. The owner approved one question to
the maintainers, posted on issue #1865 on 2026-10-27:
https://github.com/Megvii-BaseDetection/YOLOX/issues/1865#issuecomment-6433795915
It asks about the exact checkpoint (by sha256) and its nncase-converted
K230 `.kmodel`: whether the Apache-2.0 grant covers the weights,
redistribution in public device images including commercial use, the
notices required, and otherwise the terms. The investigation is paused
until a reply.

Meanwhile the file stays out of images, release assets and the repository
(`tools/vision/refused-models.sha256`). Installing it by hand on a bench unit
(`install-model.sh --general`) is how it is tested; it does not resolve the
licensing question. COLOR and LINE TRACE do not use the file and do not wait
on the answer.

**Training data (a separate question).** The publisher's tables report COCO
mAP, and `exps/default/yolox_tiny.py` trains on COCO 2017, so COCO 2017 is
the documented training set (DOCUMENTED; the training run is not
published). COCO's annotations are CC BY 4.0, and its images fall under
Flickr's terms per COCO's terms of use (VERIFIED in DATASET_PROVENANCE.md
section 3.1 on `research/yolox-traffic-training`). Whether trained weights
are an adaptation of their data is R0's U1, unresolved for both models. An
answer from the publisher on the weights would not settle it, and it is not
part of the question above.

## What follows

- **Doors source.** No model is committed, so the models do not block
  publishing the source repository. The source does name where the
  models came from and their hashes; that is description, not
  redistribution.
- **A public image.** `yolov8n.kmodel` no longer blocks it (not installed
  from 0.3.5; the helper offers DETECT, TRACK and TRAFFIC only when a
  detector file is present). From 0.3.6 the image carries R0, whose open
  points (its row) are the owner's to decide before an image with it is
  published. The vendor models still in the image
  were `face_detection_320.kmodel` (`face_detect`) and `test.kmodel`
  (`ai2d_kpu`); both packages are off from 0.3.5, so no model of unknown
  terms is left in the image
  (docs/LICENSING.md item 5); so do the other blockers in
  docs/licensing/APACHE_2_READINESS.md.
- **Replacing a model** with one whose terms are known is what R0 is: a
  detector trained by the project on licence-filtered data
  (research/yolox-traffic-training). Its row says what is still open.

## Evidence

- Model files, sizes and hashes: docs/apps/VISION.md ("The model", READ,
  FACE, RECOGNIZE), measured on unit B 2026-09-28 to 09-30 (VERIFIED);
  the image's model files listed from the built target tree
  `output/k230_pocketos_defconfig/target` on 2026-10-01 (VERIFIED).
- No licence file in the SDK's `yolo`, `face_detect`, `ai2d_kpu` packages,
  in the canmv `ai_poc` model tree, or in the LILYGO repository (VERIFIED
  locally, docs/LICENSING.md items 2, 10, 11).
- Ultralytics' licence for YOLOv8: AGPL-3.0, https://github.com/ultralytics/ultralytics
  (LICENSE) and https://www.ultralytics.com/license (DOCUMENTED; the notice
  text that recorded it, third_party/notices/texts/yolov8n-kmodel.txt, left
  the tree with the model in 0.3.5 and is in the git history).
- The canmv_rt README header comment "@License: GPL 3.0"
  (vendor/T-Display-K230_canmv_rt/README.md line 9, VERIFIED locally).
