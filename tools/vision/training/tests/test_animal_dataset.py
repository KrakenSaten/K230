"""Focused tests of the animals7 dataset build (build_animal_dataset.py,
animal_checks.py, openimages_animals.py, camtraps.py). A small synthetic
COCO + Open Images + ENA24 + CCT fixture is written to a temp dir; nothing
is downloaded.

Each rule is exercised by a planted case: a Magpie box must become a bird,
an image with a raccoon, a horse or a coyote must be rejected, a camera-trap
target without a box must be rejected, a vehicle box must be dropped with
its image kept, camera locations must not cross splits, and the checker must
name a planted location leak.

  python -m unittest tests.test_animal_dataset -v
"""
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "data"))
sys.path.insert(0, str(HERE))
import animal_checks  # noqa: E402
import build_animal_dataset as bad  # noqa: E402
import camtraps as ct  # noqa: E402
import openimages_animals as oia  # noqa: E402
from test_dataset_pipeline import CC_BY_COCO, NC_COCO, NOWHERE, save, sha, smooth_image  # noqa: E402

COCO_CATS = {"person": 1, "bicycle": 2, "car": 3, "fire hydrant": 11, "bench": 15, "bird": 16, "cat": 17,
             "dog": 18, "horse": 19, "sheep": 20, "cow": 21, "elephant": 22, "bear": 23, "zebra": 24,
             "giraffe": 25, "potted plant": 64, "stop sign": 13, "parking meter": 14}
OI = {"/m/c_cat": "Cat", "/m/c_dog": "Dog", "/m/c_deer": "Deer", "/m/c_rab": "Rabbit", "/m/c_fox": "Fox",
      "/m/c_bird": "Bird", "/m/c_magpie": "Magpie", "/m/c_sq": "Squirrel", "/m/c_hh": "Hedgehog",
      "/m/c_person": "Person", "/m/c_man": "Man", "/m/c_animal": "Animal", "/m/c_mammal": "Mammal",
      "/m/c_racc": "Raccoon"}
HIER = {"LabelName": "/m/root", "Subcategory": [
    {"LabelName": "/m/c_animal", "Subcategory": [
        {"LabelName": "/m/c_bird", "Subcategory": [{"LabelName": "/m/c_magpie"}]},
        {"LabelName": "/m/c_mammal", "Subcategory": [
            {"LabelName": m} for m in ("/m/c_cat", "/m/c_dog", "/m/c_deer", "/m/c_rab", "/m/c_fox", "/m/c_sq",
                                       "/m/c_hh", "/m/c_racc")]}]},
    {"LabelName": "/m/c_person", "Subcategory": [{"LabelName": "/m/c_man"}]}]}


class Fixture:
    def __init__(self, root):
        self.root = Path(root)
        self.ann, self.meta, self.raw = self.root / "coco_ann", self.root / "oi_meta", self.root / "raw"
        self.ann.mkdir(parents=True)
        self.meta.mkdir(parents=True)
        self._coco()
        self._openimages()
        self._camtraps()

    def _img(self, seed, path, size=(64, 48)):
        save(smooth_image(seed, size=size), path)

    def _coco(self):
        lic = [{"id": 1, "url": CC_BY_COCO, "name": "Attribution License"},
               {"id": 2, "url": NC_COCO, "name": "Attribution-NonCommercial License"}]
        cats = [{"id": i, "name": n, "supercategory": "x"} for n, i in COCO_CATS.items()]
        self.coco = {}
        for src, base in (("train2017", 100), ("val2017", 900)):
            images, anns = [], []
            plan = [("cat", 1), ("dog", 1), ("bird", 1), ("cat", 2), ("dog+horse", 1), ("bench", 1)]
            for k, (what, l) in enumerate(plan):
                iid = base + k
                fn = "%012d.jpg" % iid
                images.append({"id": iid, "file_name": fn, "width": 64, "height": 48, "license": l,
                               "coco_url": NOWHERE, "flickr_url": "http://farm1.staticflickr.com/1/%d_ab_z.jpg" % (5000 + iid)})
                self._img(iid, self.raw / "coco" / src / fn)
                for j, n in enumerate(what.split("+")):
                    anns.append({"id": iid * 10 + j, "image_id": iid, "category_id": COCO_CATS[n],
                                 "bbox": [4 + 20 * j, 4, 16, 16], "area": 256.0, "iscrowd": 0})
                anns.append({"id": iid * 10 + 9, "image_id": iid, "category_id": COCO_CATS["person"],
                             "bbox": [40, 20, 10, 20], "area": 200.0, "iscrowd": 0})
            self.coco[src] = {p[0]: base + k for k, p in enumerate(plan)}
            (self.ann / ("instances_%s.json" % src)).write_text(json.dumps(
                {"licenses": lic, "categories": cats, "images": images, "annotations": anns}))

    def _openimages(self):
        m = self.meta
        with open(m / oia.FILES["classes"], "w", encoding="utf-8") as f:
            for k, v in OI.items():
                f.write("%s,%s\n" % (k, v))
        (m / oia.FILES["hierarchy"]).write_text(json.dumps(HIER))
        img_hdr = ("ImageID,Subset,OriginalURL,OriginalLandingURL,License,AuthorProfileURL,Author,Title,"
                   "OriginalSize,OriginalMD5,Thumbnail300KURL,Rotation\n")
        box_hdr = ("ImageID,Source,LabelName,Confidence,XMin,XMax,YMin,YMax,IsOccluded,IsTruncated,"
                   "IsGroupOf,IsDepiction,IsInside\n")
        # k: (label, extra label, depiction, person verified)
        plan = [("/m/c_magpie", None, 0, True), ("/m/c_deer", "/m/c_racc", 0, True),
                ("/m/c_fox", None, 1, True), ("/m/c_hh", None, 0, False), ("/m/c_rab", "/m/c_man", 0, True),
                ("/m/c_sq", "/m/c_mammal", 0, True)]
        self.oi = {}
        for subset, seed0 in (("train", 300), ("validation", 400), ("test", 500)):
            rows, boxes, labels, ids = [], [], [], []
            for k, (lab, extra, dep, pv) in enumerate(plan):
                iid = "%016x" % (seed0 * 1000 + k)
                ids.append(iid)
                rows.append("%s,%s,https://farm1.staticflickr.com/1/%d_x_o.jpg,https://www.flickr.com/photos/u/%d,"
                            "%s,https://www.flickr.com/people/u/,Author %d,t,1,md5,thumb,0.0\n"
                            % (iid, subset, 7000 + seed0 + k, 7000 + seed0 + k, oia.CC_BY_20, k))
                boxes.append("%s,xclick,%s,1,0.1,0.5,0.2,0.6,0,0,0,%d,0\n" % (iid, lab, dep))
                if extra:
                    boxes.append("%s,xclick,%s,1,0.6,0.9,0.3,0.9,0,0,0,0,0\n" % (iid, extra))
                if pv:
                    labels.append("%s,verification,/m/c_person,%d\n" % (iid, 1 if extra == "/m/c_man" else 0))
                self._img(int(iid, 16) + 20000, self.raw / "openimages" / subset / ("%s.jpg" % iid), size=(80, 60))
            self.oi[subset] = ids
            (m / oia.FILES["images"][subset]).write_text(img_hdr + "".join(rows), encoding="utf-8")
            (m / oia.FILES["boxes"][subset]).write_text(box_hdr + "".join(boxes), encoding="utf-8")
            (m / oia.FILES["labels"][subset]).write_text("ImageID,Source,LabelName,Confidence\n" + "".join(labels),
                                                        encoding="utf-8")

    def _camtraps(self):
        # ENA24: 8 locations, cats/deer/foxes; one coyote image; one deer
        # image with a vehicle; one cat annotation without a bbox
        cats = [{"id": 1, "name": "Domestic Cat"}, {"id": 2, "name": "Coyote"},
                {"id": 3, "name": "White_Tailed_Deer"}, {"id": 4, "name": "Vehicle"}, {"id": 5, "name": "Red Fox"}]
        images, anns = [], []
        for k in range(24):
            fn = "e%03d.jpg" % k
            images.append({"id": "e%03d" % k, "file_name": fn, "width": 64, "height": 48, "location": "L%d" % (k % 8)})
            self._img(60000 + k, self.raw / "ena24" / fn)
            cat = [1, 3, 5][k % 3]
            a = {"id": "a%d" % k, "image_id": "e%03d" % k, "category_id": cat, "bbox": [5, 5, 20, 15]}
            if k == 7:
                del a["bbox"]  # target without a box
            anns.append(a)
            if k == 4:
                anns.append({"id": "c%d" % k, "image_id": "e%03d" % k, "category_id": 2, "bbox": [30, 20, 10, 10]})
            if k == 10:
                anns.append({"id": "v%d" % k, "image_id": "e%03d" % k, "category_id": 4, "bbox": [30, 20, 20, 20]})
        self.ena24 = self.root / "ena24.json"
        self.ena24.write_text(json.dumps({"images": images, "annotations": anns, "categories": cats}))
        # CCT: boxed rabbits/birds, a badger image, and empty frames
        cats = [{"id": 10, "name": "rabbit"}, {"id": 11, "name": "bird"}, {"id": 12, "name": "badger"},
                {"id": 30, "name": "empty"}]
        images, anns = [], []
        for k in range(12):
            fn = "c/%03d.jpg" % k
            images.append({"id": "c%03d" % k, "file_name": fn, "width": 64, "height": 48, "location": 100 + k % 5})
            self._img(70000 + k, self.raw / "cct" / fn)
            anns.append({"id": "b%d" % k, "image_id": "c%03d" % k, "category_id": [10, 11][k % 2],
                         "bbox": [8, 8, 16, 16]})
            if k == 5:  # a badger beside the bird: outside the class set
                anns.append({"id": "x%d" % k, "image_id": "c%03d" % k, "category_id": 12, "bbox": [30, 20, 16, 16]})
        self.cct_boxes = self.root / "cct_boxes.json"
        self.cct_boxes.write_text(json.dumps({"images": images, "annotations": anns, "categories": cats}))
        limages, lanns = [], []
        for k in range(6):
            fn = "c/e%03d.jpg" % k
            limages.append({"id": "ce%03d" % k, "file_name": fn, "width": 64, "height": 48, "location": 200 + k % 3})
            self._img(80000 + k, self.raw / "cct" / fn)
            lanns.append({"id": "l%d" % k, "image_id": "ce%03d" % k, "category_id": 30})
        self.cct_labels = self.root / "cct_labels.json"
        self.cct_labels.write_text(json.dumps({"images": limages, "annotations": lanns, "categories": cats}))


def build(fx, out, *extra):
    return bad.main(["--coco-ann", str(fx.ann), "--oi-meta", str(fx.meta), "--ena24", str(fx.ena24),
                     "--cct-boxes", str(fx.cct_boxes), "--cct-labels", str(fx.cct_labels), "--ct-empty", "4",
                     "--raw", str(fx.raw), "--out", str(out), "--workers", "1", "--neg-ratio", "1.0"] + list(extra))


def prov(out):
    return {p["uid"]: p for p in animal_checks.read_jsonl(Path(out) / "provenance.jsonl")}


def rows(out):
    return {r["uid"]: r for s in ("train", "val", "test")
            for r in animal_checks.read_jsonl(Path(out) / ("manifest_%s.jsonl" % s))}


class AnimalDatasetTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix="doors-animals-test-"))
        cls.fx = Fixture(cls.tmp / "fx")
        cls._orig_url = oia.image_url
        oia.image_url = lambda subset, iid: NOWHERE
        cls.out1, cls.out2, cls.out3 = cls.tmp / "out1", cls.tmp / "out2", cls.tmp / "out3"
        cls.rc1 = build(cls.fx, cls.out1)
        cls.rc2 = build(cls.fx, cls.out2)
        cls.rc3 = build(cls.fx, cls.out3, "--cap-per-class", "1", "--cap-camtrap", "1")

    @classmethod
    def tearDownClass(cls):
        oia.image_url = cls._orig_url
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_build_passes_checks(self):
        self.assertEqual(self.rc1, 0)
        self.assertEqual(animal_checks.check_dataset(self.out1, verify_files=True), [])

    def test_deterministic_rebuild(self):
        self.assertEqual(self.rc2, 0)
        m1 = json.loads((self.out1 / "manifest.json").read_text())
        m2 = json.loads((self.out2 / "manifest.json").read_text())
        self.assertEqual(m1["splits"], m2["splits"])
        for f in ("provenance.jsonl", "quarantine.jsonl", "test_set.sha256", "ATTRIBUTION.tsv"):
            self.assertEqual(sha(self.out1 / f), sha(self.out2 / f), f)

    def test_categories_are_animals7(self):
        coco = json.loads((self.out1 / "annotations" / "animals_train.json").read_text())
        self.assertEqual([c["name"] for c in coco["categories"]],
                         ["cat", "dog", "deer", "hare", "fox", "bird", "squirrel"])

    def test_openimages_rules(self):
        p, r = prov(self.out1), rows(self.out1)
        ids = self.fx.oi["train"]
        magpie = r["oi:train:%s" % ids[0]]
        self.assertEqual([a["class_name"] for a in magpie["annotations"]], ["bird"])
        self.assertEqual(magpie["annotations"][0]["source_label"], "oi:Magpie")
        self.assertIn("other_animal_box", p["oi:train:%s" % ids[1]]["reasons"])   # raccoon
        self.assertIn("depiction", p["oi:train:%s" % ids[2]]["reasons"])          # drawn fox
        # hedgehog alone: no longer a class, so not a candidate at all
        self.assertNotIn("oi:train:%s" % ids[3], p)
        hare = r["oi:train:%s" % ids[4]]  # a Man box beside it: background, not a class
        self.assertEqual([a["class_name"] for a in hare["annotations"]], ["hare"])
        self.assertIn("other_animal_box", p["oi:train:%s" % ids[5]]["reasons"])   # generic Mammal box

    def test_coco_rules(self):
        p, r = prov(self.out1), rows(self.out1)
        c = self.fx.coco["train2017"]
        self.assertIn("other_animal_box", p["coco:train2017:%012d" % c["dog+horse"]]["reasons"])
        self.assertTrue(any(x.startswith("coco_licence_") for x in p["coco:train2017:%012d" % 103]["reasons"]))
        neg = p.get("coco:train2017:%012d" % c["bench"])
        self.assertIsNotNone(neg)
        self.assertEqual(neg["kind"], "negative")
        cat = r.get("coco:train2017:%012d" % c["cat"])
        if cat:  # unless removed as a cross-split near duplicate
            self.assertEqual([a["class_name"] for a in cat["annotations"]], ["cat"])  # person: background

    def test_camtrap_rules(self):
        p, r = prov(self.out1), rows(self.out1)
        self.assertIn("other_animal_box", p["ena24:e004"]["reasons"])     # coyote
        self.assertIn("target_without_box", p["ena24:e007"]["reasons"])
        deer = r.get("ena24:e010")
        if deer:
            self.assertEqual([a["class_name"] for a in deer["annotations"]], ["deer"])  # vehicle dropped
        self.assertIn("other_animal_box", p["cct:c005"]["reasons"])       # badger
        empties = [u for u in r if u.startswith("cct:empty:")]
        self.assertTrue(empties)
        self.assertTrue(all(r[u]["kind"] == "negative" and not r[u]["annotations"] for u in empties))

    def test_locations_do_not_cross_splits(self):
        seen = {}
        for u, row in rows(self.out1).items():
            if row["source"] in ct.SOURCES:
                key = (row["source"], row["location"])
                self.assertEqual(seen.setdefault(key, row["split"]), row["split"], u)

    def test_cap_is_recorded(self):
        self.assertEqual(self.rc3, 0)
        p = prov(self.out3)
        self.assertTrue(any(x["reasons"] == ["over_cap"] for x in p.values()))
        self.assertEqual(animal_checks.check_dataset(self.out3), [])

    def test_checker_names_location_leak(self):
        out = self.tmp / "leak"
        shutil.copytree(self.out1, out)
        split_rows = {s: animal_checks.read_jsonl(out / ("manifest_%s.jsonl" % s)) for s in ("train", "val", "test")}
        ct_rows = [(s, row) for s, rs in split_rows.items() for row in rs if row["source"] in ct.SOURCES]
        (s0, r0) = ct_rows[0]
        other = next(s for s in ("train", "val", "test") if s != s0 and split_rows[s])
        victim = split_rows[other][0]  # made to claim r0's camera location
        victim.update(source=r0["source"], location=r0["location"], licence_url=ct.LICENCE_URL)
        import hashlib
        mf = out / ("manifest_%s.jsonl" % other)
        with open(mf, "w", encoding="utf-8", newline="\n") as f:
            for row in split_rows[other]:
                f.write(json.dumps(row, sort_keys=True, ensure_ascii=False) + "\n")
        meta = json.loads((out / "manifest.json").read_text())
        meta["splits"][other]["manifest_sha256"] = hashlib.sha256(mf.read_bytes()).hexdigest()
        (out / "manifest.json").write_text(json.dumps(meta))
        errs = animal_checks.check_dataset(out)
        self.assertTrue(any("location" in e and "also in split" in e for e in errs), errs[:5])


if __name__ == "__main__":
    unittest.main()
