"""Open Images V7 metadata for the DOORS animal detector (animals7): class
folding, per-image policy checks, reason codes.

The licence and provenance rules are those of the Traffic dataset
(openimages_traffic.py, docs/vision/DATASET_PROVENANCE.md section 4): CC BY 2.0
only, author and source URL present, rotation 0, no depictions. What differs
is the label set and how it is resolved:

- Label ids are not hard-coded. They are looked up by display name in
  oidv7-class-descriptions-boxable.csv and every name must resolve to exactly
  one id (resolve_labels). The ids used go into the dataset manifest.
- Bird folds in every boxable descendant of Bird in
  bbox_labels_600_hierarchy.json (Eagle, Owl, Duck, Magpie, ...), so a
  "Magpie" box is a bird box. The other targets fold their descendants the
  same way.
- Persons are not a class: Person boxes are not read, so a person in a
  picture is background (a person must not raise an animal detection), and
  Person need not be human-verified in the image (the Traffic rule exists
  because Person is a Traffic class).
- An image with a box of any other animal (a descendant of Animal that is
  not folded, e.g. Raccoon, Lynx, Horse, or the generic Animal/Mammal/
  Carnivore boxes) is rejected: training would teach that animal, or an
  unnamed animal, as background, and a lynx or a raccoon beside a cat or a
  fox is exactly what must not be learnt as "nothing".
"""
import csv
import json
from collections import defaultdict
from pathlib import Path

import openimages_traffic as oit

CC_BY_20 = oit.CC_BY_20
FILES = oit.FILES
read_images = oit.read_images
rotation_ok = oit.rotation_ok
image_url = oit.image_url

# DOORS label <- Open Images display names (each with all its boxable
# descendants). "Rabbit" is Open Images' only lagomorph class; hares are
# boxed as Rabbit, so it is the source of the "hare" label.
TARGET_NAMES = {
    "cat": ["Cat"],
    "dog": ["Dog"],
    "deer": ["Deer"],
    "hare": ["Rabbit"],
    "fox": ["Fox"],
    "bird": ["Bird"],
    "squirrel": ["Squirrel"],
}
ANIMAL_ROOT = "Animal"
PERSON_ROOT = "Person"  # never an "other animal", wherever the hierarchy puts it
# An image is a candidate when it has a box of one of these labels.
SELECT_LABELS = set(TARGET_NAMES)

REASONS = dict(oit.REASONS)
del REASONS["ambiguous_vehicle_box"]
REASONS["other_animal_box"] = "has a box of an animal outside the class set (or a generic Animal/Mammal box)"


def read_class_names(meta_dir):
    with open(Path(meta_dir) / FILES["classes"], encoding="utf-8") as f:
        return {r[0]: r[1] for r in csv.reader(f) if len(r) >= 2}


def _children(node):
    for c in node.get("Subcategory", []):
        yield c
        yield from _children(c)


def resolve_labels(meta_dir):
    """Return (fold, other_animals, names): fold maps label id -> DOORS label,
    other_animals is the set of animal label ids that are not folded."""
    names = read_class_names(meta_dir)
    by_name = defaultdict(list)
    for mid, n in names.items():
        by_name[n].append(mid)
    bad = {n: by_name.get(n) for ns in TARGET_NAMES.values() for n in ns + [ANIMAL_ROOT, PERSON_ROOT]
           if len(by_name.get(n, [])) != 1}
    if bad:
        raise SystemExit("Open Images class names do not resolve to one id: %s" % bad)
    hierarchy = json.loads((Path(meta_dir) / FILES["hierarchy"]).read_text(encoding="utf-8"))
    nodes = {}
    for n in [hierarchy] + list(_children(hierarchy)):
        nodes.setdefault(n["LabelName"], n)
    fold = {}
    for label, ns in TARGET_NAMES.items():
        for n in ns:
            mid = by_name[n][0]
            if mid not in nodes:
                raise SystemExit("%s (%s) is not in the box hierarchy" % (n, mid))
            for m in [mid] + [c["LabelName"] for c in _children(nodes[mid])]:
                if m in fold and fold[m] != label:
                    raise SystemExit("%s folds into both %s and %s" % (names.get(m, m), fold[m], label))
                fold[m] = label
    animal = by_name[ANIMAL_ROOT][0]
    animals = {animal} | {c["LabelName"] for c in _children(nodes[animal])}
    person = by_name[PERSON_ROOT][0]
    persons = {person} | ({c["LabelName"] for c in _children(nodes[person])} if person in nodes else set())
    other = {m for m in animals if m not in fold and m not in persons}
    return fold, other, names


def read_boxes(meta_dir, subset, wanted):
    """ImageID -> list of box dicts, labels in `wanted` only."""
    out = defaultdict(list)
    with open(Path(meta_dir) / FILES["boxes"][subset], encoding="utf-8") as f:
        header = f.readline().rstrip("\n").split(",")
        assert header[:13] == ["ImageID", "Source", "LabelName", "Confidence", "XMin", "XMax", "YMin",
                               "YMax", "IsOccluded", "IsTruncated", "IsGroupOf", "IsDepiction",
                               "IsInside"], header
        for line in f:
            p = line.rstrip("\n").split(",")
            if p[2] not in wanted:
                continue
            out[p[0]].append({"label": p[2], "source": p[1], "x0": float(p[4]), "x1": float(p[5]),
                              "y0": float(p[6]), "y1": float(p[7]), "occluded": int(p[8]),
                              "truncated": int(p[9]), "group": int(p[10]), "depiction": int(p[11]),
                              "inside": int(p[12])})
    return out


def read_human_labels(meta_dir, subset, ids, wanted):
    out = defaultdict(dict)
    with open(Path(meta_dir) / FILES["labels"][subset], encoding="utf-8") as f:
        f.readline()
        for line in f:
            p = line.rstrip("\n").split(",")
            if p[2] in wanted and p[0] in ids:
                out[p[0]][p[2]] = int(p[3])
    return out


def candidates(boxes_by_image, fold):
    return sorted(i for i, bs in boxes_by_image.items()
                  if any(fold.get(b["label"]) in SELECT_LABELS for b in bs))


def decide(image_row, boxes, fold, other):
    """Rejection reasons for one candidate (empty = accepted by metadata)."""
    reasons = []
    if image_row is None:
        return ["not_in_image_list"]
    if image_row.get("License", "") != CC_BY_20:
        reasons.append("licence_not_cc_by_2.0")
    if not image_row.get("Author", "").strip() or not image_row.get("AuthorProfileURL", "").strip():
        reasons.append("missing_author")
    if not image_row.get("OriginalURL", "").strip() or not image_row.get("OriginalLandingURL", "").strip():
        reasons.append("missing_original_url")
    if not rotation_ok(image_row.get("Rotation", "")):
        reasons.append("rotation_not_zero")
    if any(b["label"] in other for b in boxes):
        reasons.append("other_animal_box")
    tgt = [b for b in boxes if b["label"] in fold]
    if any(b["depiction"] == 1 for b in tgt):
        reasons.append("depiction")
    if any(b["inside"] == 1 for b in tgt):
        reasons.append("inside_view")
    eps = 1e-6
    if any(not (-eps <= b["x0"] < b["x1"] <= 1 + eps and -eps <= b["y0"] < b["y1"] <= 1 + eps) for b in tgt):
        reasons.append("invalid_box")
    return reasons


def person_verified(human_labels, fold):
    """Person (or a child) human-verified as present or absent in the image.
    Only needed when person is a class (see the module docstring)."""
    return any(fold.get(k) == "person" for k in human_labels)
