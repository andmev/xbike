"""Python reference ("oracle") of the firmware power model.

power_w(level, cadence_rpm) = I * (a_L + b_L * g(w)) * w,  g(w) = w / (1 + (w / wc)^2),
w = cadence_rpm * 2*pi / 60. Data: firmware/core/data/levels.csv and model.json.
"""
import csv
import json
import math
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
DATA = REPO / "firmware" / "core" / "data"
NUM_LEVELS = 16


def load_levels(levels_csv=None):
    path = Path(levels_csv) if levels_csv else DATA / "levels.csv"
    with open(path, newline="") as f:
        return {int(r["level"]): r for r in csv.DictReader(f)}


def load_model(model_json=None):
    path = Path(model_json) if model_json else DATA / "model.json"
    return json.loads(path.read_text())


def power_w(level, cadence_rpm, levels=None, model=None):
    levels = levels or load_levels()
    model = model or load_model()
    row = levels[level]
    a, b = float(row["a_rad_s2"]), float(row["b_per_s"])
    w = cadence_rpm * 2 * math.pi / 60
    wc = model["wc_rad_s"]
    g = w / (1 + (w / wc) ** 2)
    return model["inertia_kg_m2"] * (a + b * g) * w
