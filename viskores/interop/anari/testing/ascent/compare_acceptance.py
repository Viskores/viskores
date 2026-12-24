#!/usr/bin/env python3

##============================================================================
##  The contents of this file are covered by the Viskores license. See
##  LICENSE.txt for details.
##
##  By contributing to this file, all contributors agree to the Developer
##  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
##============================================================================

"""Compare captured Ascent float buffers; save metrics and comparison PNGs.

Optional report tooling requires NumPy and Pillow, not Viskores dependencies.
Captures precede annotations/compositing. RGB is linear and premultiplied.
Native and ANARI volume depths use different policies; legacy 2D camera
distances refer to different camera positions. Their differences are reported,
but must not be interpreted as ANARI depth conformance failures.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw


def channel(prefix, name, shape):
    return np.fromfile(str(prefix) + f".{name}.f32", dtype="<f4").reshape(shape)


def thumbnail(rgb):
    pixels = np.uint8(np.clip(np.flipud(rgb), 0, 1) * 255 + 0.5)
    result = Image.new("RGB", (320, 260), (20, 23, 28))
    image = Image.fromarray(pixels)
    image.thumbnail((320, 260))
    result.paste(image, ((320-image.width)//2, (260-image.height)//2))
    return result


def sheet(rows, output, depth=False):
    canvas = Image.new("RGB", (960, 34+len(rows)*292), (20, 23, 28))
    draw = ImageDraw.Draw(canvas)
    for i, title in enumerate(("Native VTK-h", "ANARI-Viskores", "Absolute difference x5")):
        draw.text((i*320+10, 10), title, fill="white")
    for index, row in enumerate(rows):
        label, images = row["label"], row["depth" if depth else "color"]
        y = 34+index*292
        for i, image in enumerate(images):
            if image is None:
                draw.text((i*320+15, y+120), "BLOCKED: unsafe cell mapper", fill="#ffbb77")
            else:
                canvas.paste(thumbnail(image), (i*320, y+28))
        draw.text((10, y+5), label, fill="white")
    canvas.save(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--require-parity", action="store_true",
                        help="Exit nonzero if any captured frame is blocked or differs")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    runs = json.loads((args.results / "runs.json").read_text())
    records, rows = [], []
    for run in runs:
        if run["backend"] != "native":
            continue
        case = run["case"]
        peer = next(r for r in runs if r["case"] == case and r["backend"] == "anari")
        for frame in run["frames"]:
            source = args.results / case / "native/frames" / frame
            target = args.results / case / "anari/frames" / frame
            meta = json.loads(source.read_text())
            h, w = meta["height"], meta["width"]
            a = channel(source.with_suffix(""), "color", (h, w, 4))
            da = channel(source.with_suffix(""), "distance", (h, w))
            za = channel(source.with_suffix(""), "projected", (h, w))
            va = np.isfinite(da)
            record = dict(case=case, frame=frame, native_assertions_passed=run["returncode"] == 0,
                          anari_assertions_passed=peer["returncode"] == 0,
                          execution_verified=peer["execution_verified"], renderer=meta["renderer"])
            b = db = zb = None
            if peer["execution_verified"] and target.exists():
                b = channel(target.with_suffix(""), "color", (h, w, 4))
                db = channel(target.with_suffix(""), "distance", (h, w))
                zb = channel(target.with_suffix(""), "projected", (h, w))
                vb = np.isfinite(db)
                valid = va & vb
                delta = np.abs(a-b)
                record.update(rgb_mae=float(delta[:, :, :3].mean()),
                              rgb_max=float(delta[:, :, :3].max()),
                              finite_distance_mask_xor=int(np.count_nonzero(va ^ vb)),
                              common_finite_distances=int(valid.sum()),
                              projected_depth_max=float(np.abs(za[valid]-zb[valid]).max()) if valid.any() else None,
                              distance_max=float(np.abs(da[valid]-db[valid]).max()) if valid.any() else None)
                comparable = case not in ("ascent_camera2d", "vtkh_batch", "vtkh_batch_point")
                rgb_tolerance = 1.e-3 if case == "ascent_volume" else 1.e-4
                passed = (record["rgb_mae"] < rgb_tolerance and record["finite_distance_mask_xor"] == 0
                          and record["projected_depth_max"] is not None
                          and record["projected_depth_max"] < 1.e-5
                          and np.allclose(da[valid], db[valid], rtol=1.e-4, atol=1.e-4))
                passed = passed and record["native_assertions_passed"] and record["anari_assertions_passed"]
                record["parity"] = "pass" if comparable and passed else "gap"
                if not comparable:
                    record["depth_policy_note"] = ("Legacy 2D camera positions differ; do not compare Euclidean depths"
                                                   if case == "ascent_camera2d" else
                                                   "Native composited volume depth is not a general ANARI entry-depth oracle")
            else:
                record["parity"] = "blocked"
                record["reason"] = "Cell association rejected before unsafe mapper indexing"
            records.append(record)
            row = dict(label=f"{case}: {Path(frame).stem}", color=[], depth=[])
            for color in (a, b):
                row["color"].append(None if color is None else
                                    color[:, :, :3]+0.18*(1-color[:, :, 3:4]))
            row["color"].append(None if b is None else np.abs(a[:, :, :3]-b[:, :, :3])*5)
            finite = [d[np.isfinite(d)] for d in (da, db) if d is not None and np.isfinite(d).any()]
            low = min(float(x.min()) for x in finite) if finite else 0
            high = max(float(x.max()) for x in finite) if finite else 1
            for distance in (da, db):
                if distance is None:
                    row["depth"].append(None)
                    continue
                hit = np.isfinite(distance)
                value = np.zeros_like(distance)
                value[hit] = (distance[hit]-low)/max(high-low, 1.e-6)
                rgb = np.stack((value, 1-value, 1-value), axis=-1)
                rgb[~hit] = (0.02, 0.03, 0.05)
                row["depth"].append(rgb)
            difference = None
            if db is not None:
                difference = np.zeros((h, w, 3), np.float32)
                common = np.isfinite(da) & np.isfinite(db)
                difference[common] = (np.abs(da[common]-db[common])/max(high-low, 1.e-6)*5)[:, None]
                difference[np.isfinite(da) ^ np.isfinite(db)] = (1, 0, 1)
            row["depth"].append(difference)
            rows.append((case, row))
    (args.output / "metrics.json").write_text(json.dumps(records, indent=2)+"\n")
    selected = [row for case, row in rows if case in
                ("ascent_surface", "ascent_range", "ascent_solid", "ascent_volume")]
    gaps = [row for case, row in rows if case == "ascent_cell" or
            (case == "ascent_camera2d" and "view_1_" in row["label"]) or
            (case == "vtkh_batch_point" and row["label"].endswith(("point_batch_0", "point_batch_10")))]
    sheet(selected, args.output / "comparisons.png")
    sheet(gaps, args.output / "gaps.png")
    sheet(selected, args.output / "depth-comparisons.png", depth=True)
    sheet(gaps, args.output / "depth-gaps.png", depth=True)
    for record in records:
        print(record["case"], record["frame"], record["parity"],
              f"RGB MAE={record.get('rgb_mae', 'N/A')}")
    if args.require_parity and any(record["parity"] != "pass" for record in records):
        raise SystemExit("Ascent acceptance is incomplete; see metrics.json")


if __name__ == "__main__":
    main()
