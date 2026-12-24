#!/usr/bin/env python3

##============================================================================
##  The contents of this file are covered by the Viskores license. See
##  LICENSE.txt for details.
##
##  By contributing to this file, all contributors agree to the Developer
##  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
##============================================================================

"""Run pinned Ascent cases through native VTK-h and the acceptance ANARI hook.

The Ascent build must contain the accompanying acceptance.patch and renderer
header. No test pass is inferred from file existence or a renderer environment
variable: device execution markers and captured frames are required.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time

CASES = [
    ("vtkh_surface", "vtkh/t_vtk-h_raytracer", "vtkh_raytracer.vtkh_serial_render"),
    ("vtkh_cell", "vtkh/t_vtk-h_raytracer", "vtkh_raytracer.vtkh_serial_cell_field"),
    ("ascent_surface", "ascent/t_ascent_render_3d", "ascent_render_3d.test_render_3d_render_default_runtime"),
    ("ascent_cell", "ascent/t_ascent_render_3d", "ascent_render_3d.acceptance_radial_cell"),
    ("ascent_range", "ascent/t_ascent_render_3d", "ascent_render_3d.test_render_3d_render_ascent_min_max"),
    ("ascent_solid", "ascent/t_ascent_render_3d", "ascent_render_3d.test_render_3d_solid_color_no_field"),
    ("ascent_camera2d", "ascent/t_ascent_render_2d", "ascent_render_2d.test_render_2d_cam"),
    ("ascent_colormap", "ascent/t_ascent_render_3d", "ascent_render_3d.test_render_3d_compressed_color_table"),
    ("ascent_volume", "ascent/t_ascent_render_3d", "ascent_render_3d.test_render_3d_compressed_color_table_hex"),
    ("vtkh_batch", "vtkh/t_vtk-h_multi_render", "vtkh_raytracer.vtkh_serial_batch"),
    ("vtkh_batch_point", "vtkh/t_vtk-h_multi_render", "vtkh_raytracer.vtkh_serial_batch_point_acceptance"),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ascent-build", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--case", action="append", choices=[c[0] for c in CASES])
    args = parser.parse_args()
    build = args.ascent_build.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    results_file = output / "runs.json"
    results = json.loads(results_file.read_text()) if results_file.exists() else []
    for name, binary, test in CASES:
        if args.case and name not in args.case:
            continue
        for backend in ("native", "anari"):
            directory = output / name / backend
            directory.mkdir(parents=True, exist_ok=True)
            capture = directory / "frames"
            if capture.exists():
                raise SystemExit(f"Use a fresh output directory; existing captures: {capture}")
            capture.mkdir()
            env = dict(os.environ)
            env["ASCENT_ACCEPTANCE_CAPTURE"] = str(capture)
            env["ASCENT_ACCEPTANCE_ANARI"] = "1" if backend == "anari" else "0"
            command = [str(build / "tests" / binary), "--gtest_filter=" + test]
            start = time.monotonic()
            with (directory / "test.log").open("w") as stream:
                run = subprocess.run(command, cwd=directory, env=env, stdout=stream,
                                     stderr=subprocess.STDOUT, timeout=600)
            log = (directory / "test.log").read_text(errors="replace")
            frames = sorted(p.name for p in capture.glob("*.json")
                            if Path(str(p)[:-5] + ".color.f32").exists())
            used_anari = "ASCENT_ACCEPTANCE backend=ANARI-viskores" in log
            result = dict(case=name, backend=backend, test=test, command=command,
                          returncode=run.returncode, seconds=time.monotonic()-start,
                          frames=frames, anari_device_executed=used_anari,
                          blocked="ASCENT_ACCEPTANCE_BLOCKED" in log,
                          source_revision="cc9980b410af34998379bedc6a7fa11a4fc08533",
                          derived_variant=name in ("vtkh_cell", "ascent_cell", "vtkh_batch_point"))
            result["execution_verified"] = bool(frames) and (
                used_anari if backend == "anari" else not used_anari)
            results = [r for r in results
                       if (r["case"], r["backend"]) != (name, backend)]
            results.append(result)
            results_file.write_text(json.dumps(results, indent=2) + "\n")
            print(f"{name} {backend}: exit={run.returncode}, frames={len(frames)}, "
                  f"ANARI={used_anari}", flush=True)
    if any(not r["execution_verified"] for r in results):
        raise SystemExit("Some cases did not render through the required backend; see runs.json")
    if any(r["returncode"] != 0 for r in results):
        raise SystemExit("Some Ascent assertions failed; see test.log and image comparisons")


if __name__ == "__main__":
    main()
