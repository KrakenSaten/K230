#!/usr/bin/env python3
"""Build the DOORS animal dataset (animals7) from COCO 2017, Open Images V7
and the LILA camera-trap sets ENA24-detection and Caltech Camera Traps.

Classes (label order = category ids 1..7): cat, dog, deer, hare, fox, bird,
squirrel. They are DOORS' own classes, not COCO-80 indices: deer, hare, fox
and squirrel are not in COCO-80. Persons are background (no class), see
openimages_animals.py.

The rules are the Traffic dataset's (build_traffic_dataset.py), and its file,
box, duplicate and near-duplicate code is used as it is:

  COCO train2017/val2017 (licence tier 'allow')  split by sha256(seed:image_id), as Traffic
  Open Images V7 train/validation/test           policy-checked (openimages_animals.py), official subsets
  ENA24, CCT (CDLA-Permissive-1.0)               split by camera location (camtraps.py)
  CCT empty frames                               negatives, seeded sample, split by location

Per-class caps (--cap-per-class, per source and split, seeded; the camera
traps have their own, lower --cap-camtrap so one camera network does not
dominate) keep the download and the class balance in hand. A capped image is
recorded as rejected with reason "over_cap", never silently dropped.

Output (OUT): as Traffic, with the prefix "animals":
  annotations/animals_{train,val,test}.json, train2017/ val2017/ test/,
  manifest_{train,val,test}.jsonl, provenance.jsonl, quarantine.jsonl,
  manifest.json, ATTRIBUTION.tsv, test_set.sha256

Usage:
  build_animal_dataset.py --raw DIR --out DIR
      [--coco-ann DIR] [--oi-meta DIR] [--ena24 FILE] [--cct-boxes FILE] [--cct-labels FILE]
      [--seed 20261004] [--cap-per-class 3000] [--cap-camtrap 1500] [--neg-ratio 0.10] [--exclude-sha256 FILE]
      [--near-dup-bits 4] [--workers 16] [--limit N] [--no-download]
Every source is optional; at least one is required.
"""
import argparse
import contextlib
import json
import os
import platform
import random
import sys
from collections import Counter, defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_traffic_dataset as btd  # noqa: E402
import camtraps as ct  # noqa: E402
import class_sets  # noqa: E402
import openimages_animals as oia  # noqa: E402
import prepare_coco_traffic as pct  # noqa: E402

CLASS_SET = "animals7"
FORMAT = "doors-animal-dataset-v1"
PREFIX = "animals"
SPLIT_DIR = btd.SPLIT_DIR
COCO_ANIMAL_ID = {"bird": 16, "cat": 17, "dog": 18}
# COCO negatives: outdoor pictures without any COCO animal (a garden or a
# road without an animal is empty).
COCO_ANIMALS = {"bird", "cat", "dog", "horse", "sheep", "cow", "elephant", "bear", "zebra", "giraffe"}
OUTDOOR_CONTEXT = {"bench", "fire hydrant", "stop sign", "parking meter", "bicycle", "car", "potted plant"}



@contextlib.contextmanager
def traffic_code_for_animals():
    """btd.finalize_boxes reads btd.CLASS_SET (class count) and
    btd.resolve_groups calls btd.keep_order. Point both at the animal set
    for the duration of a build only, and put them back: build_traffic_dataset
    must behave unchanged in the same process (its tests run beside these)."""
    saved = btd.CLASS_SET, btd.keep_order
    btd.CLASS_SET, btd.keep_order = CLASS_SET, keep_order
    try:
        yield
    finally:
        btd.CLASS_SET, btd.keep_order = saved


def names():
    return class_sets.names(CLASS_SET)


def cap_rows(rows, cap, seed, key):
    """Keep at most `cap` candidates per (source, split, main class); seeded.
    rows: list of (record_or_prov_row, main_class). Returns the set of uids
    over the cap."""
    if not cap:
        return set()
    groups = defaultdict(list)
    for r, c in rows:
        groups[(key, r["split"], c)].append(r["uid"])
    over = set()
    for g, uids in sorted(groups.items()):
        uids = sorted(uids)
        random.Random("%d:%s" % (seed, g)).shuffle(uids)
        over.update(uids[cap:])
    return over


def main_class(boxes):
    """The rarest-first label of an image, for capping: an image with a
    deer and a dog counts as a deer image."""
    order = ["deer", "hare", "fox", "squirrel", "cat", "bird", "dog"]
    present = {names()[b["class_id"]] for b in boxes}
    return next((c for c in order if c in present), "none")


# ---------------------------------------------------------------- COCO

def select_coco(ann_dir, seed, neg_ratio, cap, limit):
    _, lic_by_url, _ = pct.load_policy(False)
    labels = names()
    records, prov, inputs = [], [], {}
    for src in ("train2017", "val2017"):
        ann_file = Path(ann_dir) / ("instances_%s.json" % src)
        inputs["coco/" + ann_file.name] = pct.sha256_file(ann_file)
        coco = json.loads(ann_file.read_text())
        cat_by_name = {c["name"]: c["id"] for c in coco["categories"]}
        for n, cid in COCO_ANIMAL_ID.items():
            if cat_by_name.get(n) != cid:
                raise SystemExit("COCO category id of %s is %s, expected %d" % (n, cat_by_name.get(n), cid))
        label_of = {cid: labels.index(n) for n, cid in COCO_ANIMAL_ID.items()}
        animal_ids = {cat_by_name[n] for n in COCO_ANIMALS}
        ctx_ids = {cat_by_name[n] for n in OUTDOOR_CONTEXT}
        lic = {l["id"]: (l["url"], lic_by_url.get(l["url"], {"name": l["name"], "tier": "exclude"}))
               for l in coco["licenses"]}
        anns = defaultdict(list)
        for a in coco["annotations"]:
            anns[a["image_id"]].append(a)
        pos, neg = [], []
        for im in sorted(coco["images"], key=lambda i: i["id"]):
            al = anns.get(im["id"], [])
            cats = {a["category_id"] for a in al}
            target = {c for c in cats if c in label_of}
            if target:
                pos.append(im)
            elif not (cats & animal_ids) and (cats & ctx_ids):
                neg.append(im)
        rng = random.Random("%d:coco:%s:neg" % (seed, src))
        n_neg = int(round(len(pos) * neg_ratio))
        neg_sorted = sorted(neg, key=lambda i: i["id"])
        rng.shuffle(neg_sorted)
        neg_keep = {i["id"] for i in neg_sorted[:n_neg]}
        rows = []
        for im in pos + [i for i in neg if i["id"] in neg_keep]:
            url, p = lic[im["license"]]
            positive = im["id"] not in neg_keep
            uid = "coco:%s:%012d" % (src, im["id"])
            split = btd.split_of_coco(seed, src, im["id"])
            reasons = []
            other = {a["category_id"] for a in anns.get(im["id"], [])} & (animal_ids - set(label_of))
            if p["tier"] != "allow":
                reasons.append("coco_licence_%s" % p["tier"])
            if positive and other:
                reasons.append("other_animal_box")
            boxes = [{"class_id": label_of[a["category_id"]], "bbox": [float(v) for v in a["bbox"]],
                      "iscrowd": int(a["iscrowd"]), "source_label": "coco:%d" % a["category_id"],
                      "occluded": None, "truncated": None}
                     for a in sorted(anns.get(im["id"], []), key=lambda a: a["id"]) if a["category_id"] in label_of]
            row = {"uid": uid, "source": "coco2017", "source_id": "%s/%d" % (src, im["id"]),
                   "split": split, "kind": "positive" if positive else "negative",
                   "licence": p["name"], "licence_url": url, "licence_tier": p["tier"],
                   "author": None, "author_url": None,
                   "original_url": im["flickr_url"], "landing_url": None, "download_url": im["coco_url"],
                   "annotation_source": "COCO 2017 instances (CC BY 4.0, COCO Consortium)",
                   "decision": "rejected" if reasons else "selected", "reasons": reasons}
            prov.append(row)
            if reasons:
                continue
            rec = dict(row, raw_path="coco/%s/%s" % (src, im["file_name"]), file_name="coco/" + im["file_name"],
                       expect_size=[im["width"], im["height"]], boxes=boxes,
                       flickr_id=btd.flickr_photo_id(im["flickr_url"]))
            rows.append((rec, main_class(boxes) if positive else "negative"))
        records += apply_caps(rows, prov, cap, seed, "coco", limit)
    return records, prov, inputs


def apply_caps(rows, prov, cap, seed, key, limit):
    over = cap_rows(rows, cap, seed, key)
    if limit:
        kept = [r for r, _ in rows if r["uid"] not in over]
        over |= {r["uid"] for r in kept[limit:]}
    if over:
        for p in prov:
            if p["uid"] in over and p["decision"] == "selected":
                p["decision"], p["reasons"] = "rejected", ["over_cap"]
    return [r for r, _ in rows if r["uid"] not in over]


# ---------------------------------------------------------------- Open Images

def select_openimages(meta_dir, seed, cap, limit):
    fold, other, oi_names = oia.resolve_labels(meta_dir)
    labels = names()
    records, prov, inputs = [], [], {}
    for f in sorted(Path(meta_dir).iterdir()):
        if f.is_file():
            inputs["openimages/" + f.name] = pct.sha256_file(f)
    for subset, split in (("train", "train"), ("validation", "val"), ("test", "test")):
        boxes = oia.read_boxes(meta_dir, subset, set(fold) | other)
        cand = oia.candidates(boxes, fold)
        cs = set(cand)
        rows_meta = oia.read_images(meta_dir, subset, cs)
        human = oia.read_human_labels(meta_dir, subset, cs, set(fold))
        rows = []
        for iid in cand:
            r = rows_meta.get(iid)
            reasons = oia.decide(r, boxes[iid], fold, other)
            if not reasons and "person" in labels and not oia.person_verified(human.get(iid, {}), fold):
                reasons.append("person_unverified")
            r = r or {}
            row = {"uid": "oi:%s:%s" % (subset, iid), "source": "openimages_v7",
                   "source_id": "%s/%s" % (subset, iid), "split": split, "kind": "positive",
                   "licence": "CC BY 2.0" if r.get("License") == oia.CC_BY_20 else r.get("License"),
                   "licence_url": r.get("License"), "licence_tier": None,
                   "author": r.get("Author"), "author_url": r.get("AuthorProfileURL"),
                   "original_url": r.get("OriginalURL"), "landing_url": r.get("OriginalLandingURL"),
                   "title": r.get("Title"), "download_url": oia.image_url(subset, iid),
                   "annotation_source": "Open Images V7 boxes (CC BY 4.0, Google LLC)",
                   "decision": "rejected" if reasons else "selected", "reasons": reasons}
            prov.append(row)
            if reasons:
                continue
            bxs = [{"class_id": labels.index(fold[b["label"]]), "norm": [b["x0"], b["y0"], b["x1"], b["y1"]],
                    "iscrowd": b["group"], "source_label": "oi:" + oi_names[b["label"]],
                    "occluded": b["occluded"], "truncated": b["truncated"]}
                   for b in boxes[iid] if b["label"] in fold]
            rec = dict(row, raw_path="openimages/%s/%s.jpg" % (subset, iid), file_name="oi/%s.jpg" % iid,
                       expect_size=None, boxes=bxs,
                       flickr_id=btd.flickr_photo_id(r.get("OriginalLandingURL"), r.get("OriginalURL")),
                       human_labels={oi_names[k]: v for k, v in sorted(human.get(iid, {}).items())})
            rows.append((rec, main_class(bxs)))
        records += apply_caps(rows, prov, cap, seed, "oi", limit)
    mids = {l: sorted("%s (%s)" % (oi_names[m], m) for m, v in fold.items() if v == l) for l in labels}
    return records, prov, inputs, mids


# ---------------------------------------------------------------- camera traps

def ct_row(source, im, split, kind, reasons):
    s = ct.SOURCES[source]
    return {"uid": "%s:%s" % (source, im["id"]), "source": source, "source_id": str(im["id"]),
            "split": split, "kind": kind, "licence": ct.LICENCE, "licence_url": ct.LICENCE_URL,
            "licence_tier": None, "author": s["name"], "author_url": s["landing"],
            "original_url": s["image_base"] + im["file_name"], "landing_url": s["landing"],
            "download_url": s["image_base"] + im["file_name"],
            "annotation_source": "%s, COCO Camera Traps metadata (CDLA-Permissive-1.0)" % s["name"],
            "location": ct.group_of(im), "datetime": im.get("datetime"),
            "decision": "rejected" if reasons else "selected", "reasons": reasons}


def select_camtrap(source, meta_path, seed, cap, limit):
    meta = ct.load(meta_path)
    labels = names()
    records, prov, rows = [], [], []
    for im, boxes, reasons in ct.boxed_images(meta, labels):
        split = ct.split_of(seed, source, ct.group_of(im))
        row = ct_row(source, im, split, "positive", list(reasons))
        prov.append(row)
        if reasons:
            continue
        rec = dict(row, raw_path="%s/%s" % (source, im["file_name"]), file_name="%s/%s" % (source, im["file_name"]),
                   expect_size=[im["width"], im["height"]] if im.get("width") else None, boxes=boxes, flickr_id=None)
        rows.append((rec, main_class(boxes)))
    records += apply_caps(rows, prov, cap, seed, source, limit)
    table = {c["name"]: list(ct.category_table(meta)[c["id"]]) for c in meta["categories"]}
    return records, prov, {"%s/%s" % (source, Path(meta_path).name): pct.sha256_file(meta_path)}, table


def select_ct_empty(meta_path, seed, n, limit):
    """n empty CCT frames as negatives, seeded, split by location."""
    meta = ct.load(meta_path)
    ims = list(ct.empty_images(meta))
    random.Random("%d:cct:empty" % seed).shuffle(ims)
    keep = ims[:min(n, limit or n)]
    records, prov = [], []
    for im in sorted(keep, key=lambda i: str(i["id"])):
        split = ct.split_of(seed, "cct", ct.group_of(im))
        row = ct_row("cct", im, split, "negative", [])
        row["uid"] = "cct:empty:%s" % im["id"]
        prov.append(row)
        records.append(dict(row, raw_path="cct/%s" % im["file_name"], file_name="cct/%s" % im["file_name"],
                            expect_size=[im["width"], im["height"]] if im.get("width") else None,
                            boxes=[], flickr_id=None))
    return records, prov, {"cct/" + Path(meta_path).name: pct.sha256_file(meta_path)}


# ---------------------------------------------------------------- output

def write_outputs(out, raw, by_uid, prov, quarantine, meta):
    labels = names()
    cats = [{"id": i + 1, "name": n, "supercategory": "animal"} for i, n in enumerate(labels)]
    final = sorted(by_uid.values(), key=lambda r: r["uid"])
    for i, r in enumerate(final):
        r["image_id"] = i + 1
    ann_id = 0
    split_files = {}
    for split in ("train", "val", "test"):
        recs = [r for r in final if r["split"] == split]
        images, anns = [], []
        for r in recs:
            r["path"] = "%s/%s" % (SPLIT_DIR[split], r["file_name"])
            btd.link(raw / r["raw_path"], out / r["path"])
            images.append({"id": r["image_id"], "file_name": r["file_name"], "width": r["width"],
                           "height": r["height"], "doors_uid": r["uid"]})
            r["annotations"] = []
            for b in r["boxes_px"]:
                ann_id += 1
                anns.append({"id": ann_id, "image_id": r["image_id"], "category_id": b["class_id"] + 1,
                             "bbox": b["bbox"], "area": round(b["bbox"][2] * b["bbox"][3], 2),
                             "iscrowd": b["iscrowd"]})
                r["annotations"].append({"class_id": b["class_id"], "class_name": labels[b["class_id"]],
                                         "bbox": b["bbox"], "iscrowd": b["iscrowd"],
                                         "source_label": b["source_label"], "occluded": b["occluded"],
                                         "truncated": b["truncated"]})
        af = out / "annotations" / ("%s_%s.json" % (PREFIX, split))
        af.parent.mkdir(parents=True, exist_ok=True)
        btd.write_text_lf(af, json.dumps({"info": {"description": "DOORS %s %s split, see manifest.json"
                                                   % (CLASS_SET, split)},
                                          "images": images, "annotations": anns, "categories": cats},
                                         sort_keys=True))
        mf = out / ("manifest_%s.jsonl" % split)
        btd.write_jsonl(mf, [dict(btd.manifest_row(r), location=r.get("location")) for r in recs])
        split_files[split] = {"annotation_file": "annotations/" + af.name,
                              "annotation_sha256": pct.sha256_file(af),
                              "manifest_file": mf.name, "manifest_sha256": pct.sha256_file(mf),
                              "images": len(recs), "boxes": len(anns),
                              "boxes_per_class": {labels[k]: v for k, v in sorted(Counter(
                                  a["category_id"] - 1 for a in anns if not a["iscrowd"]).items())},
                              "images_by_source": dict(sorted(Counter(r["source"] for r in recs).items())),
                              "negatives": sum(1 for r in recs if r["kind"] == "negative"),
                              "image_list_sha256": btd.sha256_bytes("\n".join(sorted(r["sha256"] for r in recs)).encode())}
    final_uids = set(by_uid)
    for p in prov:
        if p["decision"] == "selected":
            p["decision"] = "included" if p["uid"] in final_uids else "quarantined"
    prov.sort(key=lambda p: p["uid"])
    btd.write_jsonl(out / "provenance.jsonl", prov)
    quarantine.sort(key=lambda q: (q["uid"], q["reason"]))
    btd.write_jsonl(out / "quarantine.jsonl", quarantine)
    with open(out / "ATTRIBUTION.tsv", "w", encoding="utf-8", newline="\n") as f:
        f.write("# Training images of the DOORS animal detector (animals7). Annotations: COCO Consortium\n"
                "# (CC BY 4.0), Google LLC / Open Images V7 (CC BY 4.0), filtered and relabelled; ENA24-detection\n"
                "# and Caltech Camera Traps via LILA BC (CDLA-Permissive-1.0). Images: Flickr photographers under\n"
                "# the licence named per line; camera-trap images under CDLA-Permissive-1.0 as whole datasets:\n")
        for s in ct.SOURCES.values():
            f.write("#   %s: %s\n" % (s["name"], s["citation"]))
        f.write("uid\tlicence\tlicence_url\tauthor\tauthor_url\tsource_url\n")
        for r in final:
            if r["split"] == "train":
                f.write("\t".join(str(r.get(k) or "-").replace("\t", " ") for k in
                                  ("uid", "licence", "licence_url", "author", "author_url",
                                   "landing_url" if r.get("landing_url") else "original_url")) + "\n")
    with open(out / "test_set.sha256", "w", encoding="utf-8", newline="\n") as f:
        for r in sorted((r for r in final if r["split"] == "test"), key=lambda r: r["sha256"]):
            f.write("%s  %s\n" % (r["sha256"], r["path"]))
    meta["splits"] = split_files
    for k in ("provenance.jsonl", "quarantine.jsonl", "ATTRIBUTION.tsv", "test_set.sha256"):
        meta.setdefault("files", {})[k] = pct.sha256_file(out / k)
    btd.write_text_lf(out / "manifest.json", json.dumps(meta, indent=1, sort_keys=True) + "\n")


# ---------------------------------------------------------------- main

def process(records, raw, workers, excluded, quarantine):
    """Download check, file check, boxes: the Traffic rules (btd)."""
    info = btd.inspect_all(records, raw, workers)
    by_uid, box_problems = {}, Counter()
    for r in records:
        u = r["uid"]
        fi = info[u]
        if "error" in fi:
            quarantine.append({"uid": u, "split": r["split"], "reason": fi["error"].split(":")[0], "detail": fi["error"]})
            continue
        if fi["sha256"] in excluded:
            quarantine.append({"uid": u, "split": r["split"], "reason": "on_exclusion_list"})
            continue
        if fi["exif_orientation"] not in (None, 1):
            quarantine.append({"uid": u, "split": r["split"], "reason": "exif_orientation",
                               "detail": fi["exif_orientation"]})
            continue
        w, h = fi["size"]
        if r["expect_size"] and r["expect_size"] != [w, h]:
            quarantine.append({"uid": u, "split": r["split"], "reason": "size_mismatch",
                               "detail": [r["expect_size"], [w, h]]})
            continue
        boxes, probs = btd.finalize_boxes(r, w, h)
        box_problems.update(probs)
        if probs:
            quarantine.append({"uid": u, "split": r["split"], "reason": "annotation_fixed",
                               "detail": dict(probs), "image_kept": True})
        if r["kind"] == "positive" and not any(not b["iscrowd"] for b in boxes):
            quarantine.append({"uid": u, "split": r["split"], "reason": "no_valid_target_box"})
            continue
        r.update(width=w, height=h, sha256=fi["sha256"], bytes=fi["bytes"], dhash=fi["dhash"],
                 exif_orientation=fi["exif_orientation"], luma_mean=fi["luma_mean"],
                 luma_std=fi["luma_std"], boxes_px=boxes)
        by_uid[u] = r
    return by_uid, box_problems


def keep_order(rec):
    return (btd.SPLIT_PRIORITY[rec["split"]], {"coco2017": 0, "openimages_v7": 1}.get(rec["source"], 2), rec["uid"])


def main(argv=None):
    with traffic_code_for_animals():
        return _main(argv)


def _main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw", required=True, help="download cache: RAW/coco/, RAW/openimages/, RAW/ena24/, RAW/cct/")
    ap.add_argument("--out", required=True)
    ap.add_argument("--coco-ann")
    ap.add_argument("--oi-meta")
    ap.add_argument("--ena24")
    ap.add_argument("--cct-boxes")
    ap.add_argument("--cct-labels", help="image-level CCT labels, for empty-frame negatives")
    ap.add_argument("--seed", type=int, default=20261004)
    ap.add_argument("--cap-per-class", type=int, default=3000, help="per source, split and main class; 0 = no cap")
    ap.add_argument("--cap-camtrap", type=int, default=1500, help="the same for ENA24 and CCT; 0 = no cap")
    ap.add_argument("--neg-ratio", type=float, default=0.10, help="COCO outdoor negatives, of COCO positives")
    ap.add_argument("--ct-empty", type=int, default=3000, help="CCT empty frames as negatives")
    ap.add_argument("--exclude-sha256")
    ap.add_argument("--near-dup-bits", type=int, default=4)
    ap.add_argument("--workers", type=int, default=16)
    ap.add_argument("--limit", type=int, default=0, help="per source and split, for smoke tests only")
    ap.add_argument("--no-download", action="store_true", help="select and report candidates only")
    args = ap.parse_args(argv)
    if not any((args.coco_ann, args.oi_meta, args.ena24, args.cct_boxes)):
        ap.error("give at least one source")

    out, raw = Path(args.out), Path(args.raw)
    records, prov, inputs, report = [], [], {}, {}
    if args.coco_ann:
        print("selecting COCO ...", flush=True)
        r, p, i = select_coco(args.coco_ann, args.seed, args.neg_ratio, args.cap_per_class, args.limit)
        records += r; prov += p; inputs.update(i)
    if args.oi_meta:
        print("selecting Open Images ...", flush=True)
        r, p, i, mids = select_openimages(args.oi_meta, args.seed, args.cap_per_class, args.limit)
        records += r; prov += p; inputs.update(i); report["openimages_labels"] = mids
    for source, path in (("ena24", args.ena24), ("cct", args.cct_boxes)):
        if path:
            print("selecting %s ..." % source, flush=True)
            r, p, i, table = select_camtrap(source, path, args.seed, args.cap_camtrap, args.limit)
            records += r; prov += p; inputs.update(i); report["%s_categories" % source] = table
    if args.cct_labels and args.ct_empty:
        r, p, i = select_ct_empty(args.cct_labels, args.seed, args.ct_empty, args.limit)
        records += r; prov += p; inputs.update(i)

    sel = Counter((r["source"], r["split"]) for r in records)
    print("selected:", dict(sorted(("%s/%s" % k, v) for k, v in sel.items())), flush=True)
    if args.no_download:
        out.mkdir(parents=True, exist_ok=True)
        btd.write_jsonl(out / "provenance_candidates.jsonl", sorted(prov, key=lambda p: p["uid"]))
        btd.write_text_lf(out / "selection.json", json.dumps({
            "selected": {"%s/%s" % k: v for k, v in sorted(sel.items())},
            "selected_by_class": dict(sorted(Counter(
                main_class(r["boxes"]) if r["kind"] == "positive" else "negative" for r in records).items())),
            "rejected_reasons": dict(Counter(x for p in prov for x in p["reasons"])), **report}, indent=1) + "\n")
        return 0

    quarantine = []
    print("fetching %d images ..." % len(records), flush=True)
    failed = btd.fetch(records, raw, max(4, args.workers * 2))
    for r in records:
        if r["uid"] in failed:
            quarantine.append({"uid": r["uid"], "split": r["split"], "reason": "download_failed", "detail": failed[r["uid"]]})
    excluded = set()
    if args.exclude_sha256:
        for line in Path(args.exclude_sha256).read_text().splitlines():
            if line.strip() and not line.startswith("#"):
                excluded.add(line.split()[0].lower())
    print("inspecting files ...", flush=True)
    by_uid, box_problems = process([r for r in records if r["uid"] not in failed], raw, args.workers,
                                   excluded, quarantine)

    # duplicates: test > val > train, then COCO > OI > camera traps (keep_order)
    by_hash, by_flickr = defaultdict(list), defaultdict(list)
    for r in by_uid.values():
        by_hash[r["sha256"]].append(r["uid"])
        if r.get("flickr_id"):
            by_flickr[r["flickr_id"]].append(r["uid"])
    btd.resolve_groups(by_hash, by_uid, "exact_duplicate", quarantine)
    btd.resolve_groups(by_flickr, by_uid, "same_flickr_photo", quarantine)
    pairs = btd.near_duplicate_pairs(sorted((u, r["dhash"]) for u, r in by_uid.items()), args.near_dup_bits)
    within = []
    for a, b, d in pairs:
        if a not in by_uid or b not in by_uid:
            continue
        ra, rb = by_uid[a], by_uid[b]
        if ra["split"] == rb["split"]:
            within.append({"a": a, "b": b, "bits": d, "split": ra["split"]})
            continue
        keeper, loser = sorted((ra, rb), key=keep_order)
        quarantine.append({"uid": loser["uid"], "split": loser["split"], "reason": "near_duplicate_cross_split",
                           "key": "dhash<=%d (%d)" % (args.near_dup_bits, d), "kept": keeper["uid"],
                           "kept_split": keeper["split"]})
        del by_uid[loser["uid"]]

    from PIL import __version__ as pil_version
    labels = names()
    meta = {
        "format": FORMAT, "class_set": CLASS_SET, "classes": labels,
        "class_mapping": [{"class_id": i, "category_id": i + 1, "name": n} for i, n in enumerate(labels)],
        "seed": args.seed,
        "rules": {
            "coco": {"licence_policy": {"file": "provenance/coco_licence_policy.json",
                                        "sha256_lf": btd.sha256_text_lf(pct.POLICY), "tiers": ["allow"]},
                     "labels": COCO_ANIMAL_ID, "negatives": "no COCO animal, one of %s; ratio %.2f of positives, seeded"
                     % (sorted(OUTDOOR_CONTEXT), args.neg_ratio),
                     "other_animals": "a box of %s rejects a positive image" % sorted(COCO_ANIMALS - set(COCO_ANIMAL_ID)),
                     "split": "as Traffic (build_traffic_dataset.split_of_coco)"},
            "openimages": {"licence": oia.CC_BY_20, "target_names": oia.TARGET_NAMES,
                           "fold": "each target name with all its boxable descendants (hierarchy)",
                           "reject_reasons": oia.REASONS, "split": "official subsets"},
            "camera_traps": {"licence": ct.LICENCE_URL, "owner_decision": "2026-12-03: CDLA-Permissive-1.0 accepted",
                             "category_map": ct.CATEGORY_MAP, "unmapped_category": "image rejected (other_animal_box)",
                             "split": "h = first 8 hex of sha256('doors-split:SEED:SOURCE:LOCATION'); "
                                      "h mod 20 = 0-1 test, 2 val, else train",
                             "empty_frames": "%d CCT frames whose every label is empty, seeded" % args.ct_empty},
            "cap_per_class": "%d per source, split and main class (rarest label of the image), seeded; "
                             "camera traps %d; excess recorded as over_cap" % (args.cap_per_class, args.cap_camtrap),
            "file_checks": "as Traffic: full decode, EXIF orientation absent or 1, metadata size must match",
            "box_checks": "as Traffic: inside the image (+-1 px, clipped), >= 1 px, same-class IoU >= %.2f dropped"
                          % btd.DUP_IOU,
            "exact_duplicates": "same sha256 or Flickr photo id: kept by split test>val>train, then COCO>OI>camera trap",
            "near_duplicates": "64-bit dHash, Hamming <= %d; across splits the lower-priority copy is removed"
                               % args.near_dup_bits,
            "exclusion_list": {"file": args.exclude_sha256, "entries": len(excluded)},
            "limit": args.limit,
        },
        "inputs": inputs, "tools": {"python": platform.python_version(), "pillow": pil_version},
        "command": "build_animal_dataset.py " + " ".join(
            a if not os.path.isabs(a) else "<%s>" % Path(a).name for a in (argv or sys.argv[1:])),
        "counts": {"selected": {"%s/%s" % k: v for k, v in sorted(sel.items())},
                   "quarantined": dict(Counter(q["reason"] for q in quarantine if not q.get("image_kept"))),
                   "box_problems": dict(box_problems), "near_duplicates_within_split": len(within)},
        **report,
    }
    out.mkdir(parents=True, exist_ok=True)
    btd.write_jsonl(out / "near_duplicates_within_split.jsonl", within)
    meta["files"] = {"near_duplicates_within_split.jsonl": pct.sha256_file(out / "near_duplicates_within_split.jsonl")}
    write_outputs(out, raw, by_uid, prov, quarantine, meta)
    import animal_checks
    errors = animal_checks.check_dataset(out)
    print(json.dumps({s: {k: d[k] for k in ("images", "boxes", "negatives", "boxes_per_class")}
                      for s, d in meta["splits"].items()}, indent=1))
    if errors:
        print("DATASET CHECK FAILED:\n  " + "\n  ".join(errors[:50]))
        return 1
    print("dataset checks: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
