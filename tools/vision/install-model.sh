#!/usr/bin/env bash
# Put a detector model on a unit by hand, for the Vision app
# (docs/apps/VISION.md, "The model" and "GENERAL 80").
#
# Usage: install-model.sh <unit ip> [/path/to/T-Display-K230 checkout]
#        POCKETOS_VISION_MODEL_FILE=<file> install-model.sh <unit ip>
#        install-model.sh --general <file> <unit ip>
#        install-model.sh --general365 <file> <unit ip>
#        install-model.sh --animals7 <file> <unit ip>
#        install-model.sh --as <name> <file> <unit ip>
#
# Without --general: the helper's own default, yolov8n.kmodel, from the pinned
# SDK (or another file to try, POCKETOS_VISION_MODEL_FILE), copied to where
# pos-vision reads it; it prints its hash for the gate sheet and says whether
# that is the pinned file (yolov8n.kmodel.sha256). No image has carried it since
# 0.3.5. The model is AGPL-3.0 and may be used on internal units only
# (docs/LICENSING.md, item 10).
#
# With --general: GENERAL 80, the upstream YOLOX-Tiny 416 file that Vision's
# MODEL button offers beside R0 (80 COCO classes). Only the file whose sha256
# is in general-80-model.sha256 is copied - the one the unit A A/B gate passed
# with - under the name Vision looks for. Its weights carry no licence statement
# (MODEL_LICENSES.md): it is for bench units, by hand, and is refused in an
# image. How to obtain it is in docs/apps/VISION.md, "GENERAL 80".
#
# With --general365: GENERAL 365, PP-YOLOE+ s Objects365 at 320 (a8w8), the
# third choice of the MODEL button (365 classes). Only the file whose sha256 is
# in general-365-model.sha256 is copied - the one validated on unit B on
# 2026-11-13. Its weights and its training data carry no licence settled for
# Doors (MODEL_LICENSES.md): bench units only, by hand, refused in an image.
#
# With --animals7: ANIMALS 7, DOORS' own YOLOX-Tiny 416 trained on seven
# animals (GitHub pre-release animals7-r1, model.kmodel), the fourth choice of
# the MODEL button. Only the file whose sha256 is in animals7-model.sha256 is
# copied, as det-animals7-yolox-tiny-416.kmodel, and its class names
# (animals7.labels, in the order of its scores) beside it as
# det-animals7-yolox-tiny-416.labels: without them the helper refuses a
# 7-class model (vision_labels.h). Its training data's licences are not
# settled for an image (MODEL_LICENSES.md): bench units only, by hand,
# refused in an image.
#
# With --as NAME: any detector to try on a bench, as NAME.kmodel, with its
# class names beside it as NAME.labels when the file has a sidecar
# (<file without .kmodel>.labels). Nothing is pinned and no name Vision or
# the image already uses is taken (yolov8n and the det-* files above), so
# nothing installed is overwritten. Run it with
#   pos-vision probe --model /usr/share/doors/vision/NAME.kmodel
#   pos-vision bench 200 --model /usr/share/doors/vision/NAME.kmodel
# (or POCKETOS_VISION_MODEL=... for the helper's default).
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
DEST=/usr/share/doors/vision

LABELS=""
LABELS_NAME=""
if [ "${1:-}" = "--animals7" ]; then
    MODEL="${2:?usage: install-model.sh --animals7 <file> <unit ip>}"
    UNIT="${3:?usage: install-model.sh --animals7 <file> <unit ip>}"
    NAME=det-animals7-yolox-tiny-416.kmodel
    LABELS="${SCRIPT_DIR}/animals7.labels"
    LABELS_NAME=det-animals7-yolox-tiny-416.labels
    [ -f "${MODEL}" ] || { echo "no model at ${MODEL}" >&2; exit 1; }
    sha=$(sha256sum "${MODEL}" | cut -c1-64)
    pin=$(cut -c1-64 "${SCRIPT_DIR}/animals7-model.sha256")
    echo "model ${MODEL}: $(stat -c %s "${MODEL}") bytes, sha256 ${sha}"
    if [ "${sha}" != "${pin}" ]; then
        echo "refused: not the animals7 R1 file (sha256 ${pin})" >&2
        exit 2
    fi
elif [ "${1:-}" = "--as" ]; then
    BASE="${2:?usage: install-model.sh --as <name> <file> <unit ip>}"
    MODEL="${3:?usage: install-model.sh --as <name> <file> <unit ip>}"
    UNIT="${4:?usage: install-model.sh --as <name> <file> <unit ip>}"
    BASE="${BASE%.kmodel}"
    case "${BASE}" in
        ""|*[!a-z0-9_-]*) echo "refused: a name is a-z, 0-9, _ and - only" >&2; exit 2 ;;
        yolov8n|det-r0-traffic6-yolox-tiny-416|det-upstream-yolox-tiny-416|det-general365-ppyoloe-s-320|\
        det-animals7-yolox-tiny-416|text_det|text_rec|face_det|face_embed|seg_pp_liteseg_t|inst_yolov8n_seg)
            echo "refused: ${BASE} is a name Vision already uses" >&2; exit 2 ;;
    esac
    NAME="${BASE}.kmodel"
    [ -f "${MODEL}" ] || { echo "no model at ${MODEL}" >&2; exit 1; }
    sidecar="${MODEL%.kmodel}.labels"
    if [ -f "${sidecar}" ]; then
        LABELS="${sidecar}"
        LABELS_NAME="${BASE}.labels"
    fi
    echo "model ${MODEL}: $(stat -c %s "${MODEL}") bytes, sha256 $(sha256sum "${MODEL}" | cut -c1-64)"
    echo "labels: ${LABELS:-none (the helper names 80 or 365 classes from its compiled lists, and refuses any other count)}"
elif [ "${1:-}" = "--general" ] || [ "${1:-}" = "--general365" ]; then
    MODEL="${2:?usage: install-model.sh --general|--general365 <file> <unit ip>}"
    UNIT="${3:?usage: install-model.sh --general|--general365 <file> <unit ip>}"
    if [ "$1" = "--general365" ]; then
        NAME=det-general365-ppyoloe-s-320.kmodel
        PIN_FILE="${SCRIPT_DIR}/general-365-model.sha256"
        WHAT="GENERAL 365 file validated on unit B"
    else
        NAME=det-upstream-yolox-tiny-416.kmodel
        PIN_FILE="${SCRIPT_DIR}/general-80-model.sha256"
        WHAT="GENERAL 80 file the A/B gate passed with"
    fi
    [ -f "${MODEL}" ] || { echo "no model at ${MODEL}" >&2; exit 1; }
    sha=$(sha256sum "${MODEL}" | cut -c1-64)
    pin=$(cut -c1-64 "${PIN_FILE}")
    echo "model ${MODEL}: $(stat -c %s "${MODEL}") bytes, sha256 ${sha}"
    if [ "${sha}" != "${pin}" ]; then
        echo "refused: not the ${WHAT} (sha256 ${pin})" >&2
        exit 2
    fi
else
    UNIT="${1:?usage: install-model.sh <unit ip> [vendor checkout]}"
    VENDOR_DIR="${2:-${POCKETOS_VENDOR_DIR:-${REPO_DIR}/vendor/T-Display-K230}}"
    MODEL="${POCKETOS_VISION_MODEL_FILE:-${VENDOR_DIR}/k230_linux_sdk/buildroot-overlay/package/yolo/utils/yolov8n.kmodel}"
    NAME=yolov8n.kmodel
    [ -f "${MODEL}" ] || { echo "no model at ${MODEL}" >&2; exit 1; }
    sha=$(sha256sum "${MODEL}" | cut -c1-64)
    echo "model ${MODEL}: $(stat -c %s "${MODEL}") bytes, sha256 ${sha}"
    if [ "${sha}" = "$(cut -c1-64 "${SCRIPT_DIR}/yolov8n.kmodel.sha256")" ]; then
        echo "this is the pinned model"
    else
        echo "NOTE: this is not the pinned model (${SCRIPT_DIR}/yolov8n.kmodel.sha256)"
    fi
fi
ssh "root@${UNIT}" "mkdir -p ${DEST}"
scp -q "${MODEL}" "root@${UNIT}:${DEST}/${NAME}"
if [ -n "${LABELS}" ]; then
    scp -q "${LABELS}" "root@${UNIT}:${DEST}/${LABELS_NAME}"
    ssh "root@${UNIT}" "sha256sum ${DEST}/${NAME} ${DEST}/${LABELS_NAME}; df -h / | tail -1"
else
    ssh "root@${UNIT}" "sha256sum ${DEST}/${NAME}; df -h / | tail -1"
fi
