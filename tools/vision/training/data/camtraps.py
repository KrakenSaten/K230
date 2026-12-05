"""LILA BC camera-trap sources for the DOORS animal detector: ENA24-detection
and Caltech Camera Traps (CCT). They add what COCO and Open Images lack:
animals at dusk and at night (infrared, grey pictures), seen from a fixed
camera, small and partly hidden.

Both are released under the Community Data License Agreement, permissive
variant, version 1.0 (CDLA-Permissive-1.0, https://cdla.io/permissive-1-0/),
as whole datasets: there is no per-image licence or author. Owner decision
2026-12-03: CDLA-Permissive-1.0 is accepted for DOORS training data.

Metadata (COCO Camera Traps format: images with file_name, width, height and
optionally location / seq_id / datetime; annotations with image_id,
category_id and an optional pixel bbox [x, y, w, h]):

  ena24.json                          https://lila.science/datasets/ena24detection
  caltech_bboxes_20200316.json        https://lila.science/datasets/caltech-camera-traps
  caltech_camera_traps.json (unzip)   image-level labels, used for empty frames only

Category names are matched case-insensitively after replacing '_' and '-'
with ' '. A name in CATEGORY_MAP maps to a DOORS label (or None: the box is
dropped, the image is kept, e.g. vehicles). A category that is in neither
CATEGORY_MAP nor EMPTY is an animal outside the class set: its images are
rejected ("other_animal_box"), for the reason given in openimages_animals.py.

Splits: by camera location, never by image. A camera-trap location gives
hundreds of near-identical frames; split by image, the test set would hold
the training frames' twins. h = first 8 hex of sha256('doors-split:SEED:
SOURCE:LOCATION'), h mod 20 = 0-1 test, 2 val, else train. An image without
a location falls back to its seq_id, then to its own id.
"""
import hashlib
import json
from collections import defaultdict
from pathlib import Path

LICENCE = "CDLA-Permissive-1.0"
LICENCE_URL = "https://cdla.io/permissive-1-0/"

SOURCES = {
    "ena24": {
        "name": "ENA24-detection (LILA BC)",
        "citation": "Yousif H, Kays R, He Z. Dynamic Programming Selection of Object Proposals for "
                    "Sequence-Level Animal Species Classification in the Wild. IEEE TCSVT, 2019.",
        "image_base": "https://storage.googleapis.com/public-datasets-lila/ena24/images/",
        "landing": "https://lila.science/datasets/ena24detection",
    },
    "cct": {
        "name": "Caltech Camera Traps (LILA BC)",
        "citation": "Beery S, Van Horn G, Perona P. Recognition in Terra Incognita. ECCV 2018.",
        "image_base": "https://storage.googleapis.com/public-datasets-lila/caltech-unzipped/cct_images/",
        "landing": "https://lila.science/datasets/caltech-camera-traps",
    },
}

CATEGORY_MAP = {
    # cat
    "domestic cat": "cat", "cat": "cat",
    # dog
    "dog": "dog",
    # deer
    "white tailed deer": "deer", "deer": "deer",
    # hare (cottontails and hares)
    "eastern cottontail": "hare", "rabbit": "hare",
    # fox
    "red fox": "fox", "grey fox": "fox", "gray fox": "fox", "fox": "fox",
    # bird
    "bird": "bird", "american crow": "bird", "wild turkey": "bird", "chicken": "bird",
    # squirrel
    "squirrel": "squirrel", "eastern gray squirrel": "squirrel", "eastern fox squirrel": "squirrel",
    # not a target, not an animal: box dropped, image kept (persons are
    # background in animals7, see openimages_animals.py)
    "human": None, "person": None, "vehicle": None, "car": None,
}
EMPTY = {"empty"}


def norm(name):
    return " ".join(name.lower().replace("_", " ").replace("-", " ").split())


def split_of(seed, source, group):
    h = int(hashlib.sha256(("doors-split:%d:%s:%s" % (seed, source, group)).encode()).hexdigest()[:8], 16)
    r = h % 20
    return "test" if r < 2 else "val" if r == 2 else "train"


def group_of(im):
    for k in ("location", "seq_id"):
        v = im.get(k)
        if v not in (None, ""):
            return "%s=%s" % (k, v)
    return "image=%s" % im["id"]


def load(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def category_table(meta):
    """category id -> ('label', DOORS label or None) | ('empty', None) | ('other', name)."""
    out = {}
    for c in meta["categories"]:
        n = norm(c["name"])
        if n in CATEGORY_MAP:
            out[c["id"]] = ("label", CATEGORY_MAP[n])
        elif n in EMPTY:
            out[c["id"]] = ("empty", None)
        else:
            out[c["id"]] = ("other", c["name"])
    return out


def boxed_images(meta, labels):
    """Candidates from a boxed COCO-CT file: images with at least one box of a
    target label. Yields (image, boxes, reasons). Boxes are pixel
    [x, y, w, h] with the DOORS class id; a target annotation without a bbox
    rejects the image (an animal the model would learn as background)."""
    cats = category_table(meta)
    anns = defaultdict(list)
    for a in meta["annotations"]:
        anns[a["image_id"]].append(a)
    for im in sorted(meta["images"], key=lambda i: str(i["id"])):
        al = anns.get(im["id"], [])
        kinds = [cats.get(a["category_id"], ("other", "unknown id %s" % a["category_id"])) for a in al]
        if not any(k[0] == "label" and k[1] in labels for k in kinds):
            continue
        reasons, boxes = [], []
        for a, k in zip(al, kinds):
            if k[0] == "other":
                reasons.append("other_animal_box")
            elif k[0] == "label" and k[1] is not None:
                if not a.get("bbox"):
                    reasons.append("target_without_box")
                    continue
                boxes.append({"class_id": labels.index(k[1]), "bbox": [float(v) for v in a["bbox"]],
                              "iscrowd": 0, "source_label": "ct:%s" % next(
                                  c["name"] for c in meta["categories"] if c["id"] == a["category_id"]),
                              "occluded": None, "truncated": None})
        yield im, boxes, sorted(set(reasons))


def empty_images(meta):
    """Images whose every image-level label is 'empty' (no animal, no person,
    no vehicle): negatives, many of them at night."""
    cats = category_table(meta)
    anns = defaultdict(list)
    for a in meta["annotations"]:
        anns[a["image_id"]].append(a)
    for im in sorted(meta["images"], key=lambda i: str(i["id"])):
        al = anns.get(im["id"], [])
        if al and all(cats.get(a["category_id"], ("other",))[0] == "empty" for a in al):
            yield im
