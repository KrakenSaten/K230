#!/usr/bin/env python3
"""Write subsets of an animals7 split's COCO file by image source, for
train_loop.py --eval-only with DOORS_EVAL_ANN:

  annotations/animals_<split>_camtrap.json   ENA24 + CCT (fixed cameras, dusk, night/IR)
  annotations/animals_<split>_photo.json     COCO + Open Images (Flickr photos)

The source comes from manifest_<split>.jsonl (doors_uid -> source). Images,
boxes and categories are copied unchanged; only the image list is filtered.
Prints the image and box counts of each subset.

Usage: animals_subsets.py DATA_DIR [--split test]
"""
import argparse
import json
from pathlib import Path

CAMTRAP = {"ena24", "cct"}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("data")
    ap.add_argument("--split", default="test", choices=["val", "test"])
    a = ap.parse_args()
    d = Path(a.data)
    src = {}
    with open(d / ("manifest_%s.jsonl" % a.split), encoding="utf-8") as f:
        for line in f:
            r = json.loads(line)
            src[r["uid"]] = r["source"]
    coco = json.loads((d / "annotations" / ("animals_%s.json" % a.split)).read_text())
    out = {}
    for name, keep in (("camtrap", lambda s: s in CAMTRAP), ("photo", lambda s: s not in CAMTRAP)):
        imgs = [i for i in coco["images"] if keep(src[i["doors_uid"]])]
        ids = {i["id"] for i in imgs}
        anns = [x for x in coco["annotations"] if x["image_id"] in ids]
        f = d / "annotations" / ("animals_%s_%s.json" % (a.split, name))
        f.write_text(json.dumps(dict(coco, images=imgs, annotations=anns), sort_keys=True))
        out[f.name] = {"images": len(imgs), "boxes": len(anns)}
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main()
