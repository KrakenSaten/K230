#!/usr/bin/env bash
# Fetch the metadata the animal dataset is selected from (no images):
#   W/coco/annotations/instances_{train,val}2017.json   (COCO, CC BY 4.0; 241 MB zip)
#   W/openimages/meta/...                               (Open Images V7, 11 files, ~3.5 GB)
#   W/lila/ena24.json                                   (ENA24-detection, CDLA-Permissive-1.0)
#   W/lila/caltech_bboxes_20200316.json                 (CCT boxes, CDLA-Permissive-1.0)
#   W/lila/caltech_camera_traps.json                    (CCT image-level labels, for empty frames)
# Existing files are kept (rerun to resume). sha256 of every file goes to
# W/meta_sha256.txt; build_animal_dataset.py records them in its manifest.
#
# Usage: fetch_animal_meta.sh W
set -euo pipefail
W=$(mkdir -p "$1" && cd "$1" && pwd)
get() {  # url dest
    [ -s "$2" ] && { echo "have $(basename "$2")"; return; }
    mkdir -p "$(dirname "$2")"
    echo "get  $(basename "$2")"
    curl -fSL --retry 3 -o "$2.part" "$1" && mv "$2.part" "$2"
}

# COCO 2017 annotations
get http://images.cocodataset.org/annotations/annotations_trainval2017.zip "$W/coco/annotations_trainval2017.zip"
[ -s "$W/coco/annotations/instances_train2017.json" ] || \
    (cd "$W/coco" && unzip -q -o annotations_trainval2017.zip annotations/instances_train2017.json annotations/instances_val2017.json)

# Open Images V7 metadata (the list in tools/vision/training/README.md, step 4b)
for f in v7/oidv7-class-descriptions-boxable.csv 2018_04/bbox_labels_600_hierarchy.json \
         2018_04/train/train-images-boxable-with-rotation.csv 2018_04/validation/validation-images-with-rotation.csv \
         2018_04/test/test-images-with-rotation.csv v6/oidv6-train-annotations-bbox.csv \
         v5/validation-annotations-bbox.csv v5/test-annotations-bbox.csv \
         v5/train-annotations-human-imagelabels-boxable.csv v5/validation-annotations-human-imagelabels-boxable.csv \
         v5/test-annotations-human-imagelabels-boxable.csv; do
    get "https://storage.googleapis.com/openimages/$f" "$W/openimages/meta/$(basename "$f")"
done

# LILA camera traps
get https://storage.googleapis.com/public-datasets-lila/ena24/ena24.json "$W/lila/ena24.json"
get https://storage.googleapis.com/public-datasets-lila/caltechcameratraps/labels/caltech_bboxes_20200316.json \
    "$W/lila/caltech_bboxes_20200316.json"
get https://storage.googleapis.com/public-datasets-lila/caltechcameratraps/labels/caltech_camera_traps.json.zip \
    "$W/lila/caltech_camera_traps.json.zip"
# The zip's member name is not documented on LILA: unpack into its own
# folder and link the one JSON in it as caltech_camera_traps.json.
if [ ! -s "$W/lila/caltech_camera_traps.json" ]; then
    (cd "$W/lila" && rm -rf cct_labels && unzip -q -o caltech_camera_traps.json.zip -d cct_labels)
    n=$(find "$W/lila/cct_labels" -name '*.json' | wc -l | tr -d ' ')
    [ "$n" = 1 ] || { echo "expected one JSON in caltech_camera_traps.json.zip, found $n" >&2; exit 1; }
    ln -sf "$(find "$W/lila/cct_labels" -name '*.json')" "$W/lila/caltech_camera_traps.json"
fi
ls "$W/lila/"*.json

(cd "$W" && find coco/annotations openimages/meta lila -type f \( -name '*.json' -o -name '*.csv' \) | sort \
    | xargs shasum -a 256) > "$W/meta_sha256.txt"
echo "metadata in $W ($(wc -l < "$W/meta_sha256.txt") files hashed in meta_sha256.txt)"
