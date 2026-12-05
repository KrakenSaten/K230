# A regular package, not a namespace directory: YOLOX (on PYTHONPATH during
# training runs) ships a regular package named "tests", which would otherwise
# shadow this one in `python -m unittest tests.<module>` (run_animals.sh,
# 2026-12-03).
