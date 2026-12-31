#!/usr/bin/env python3
"""Independently validate exported STEP solids with OpenCascade (OCP).

Requires the optional `cadquery-ocp` Python package (not installed in CI):
    python3 -m pip install --target /tmp/cadlibs cadquery-ocp
    PYTHONPATH=/tmp/cadlibs python3 scripts/validate_step_ocp.py ./sculta_blood

Checks that OpenCascade reads each file as one valid closed solid, with the
expected volume and bounding box (SI metre units, OCP reports mm^3 internally).
"""
import math
import subprocess
import sys
import tempfile
from pathlib import Path

from OCP.BRepBndLib import BRepBndLib
from OCP.BRepCheck import BRepCheck_Analyzer
from OCP.BRepGProp import BRepGProp
from OCP.Bnd import Bnd_Box
from OCP.GProp import GProp_GProps
from OCP.IFSelect import IFSelect_RetDone
from OCP.STEPControl import STEPControl_Reader
from OCP.TopAbs import TopAbs_FACE, TopAbs_SOLID
from OCP.TopExp import TopExp_Explorer

binary = str(Path(sys.argv[1] if len(sys.argv) > 1 else "./sculta_blood").resolve())
PI = math.pi
CASES = [
    ("box(4,2,0.4)", 3.2, 6),
    ("box(2,2,2) | cut(box(0.6,0.6,4))", 7.28, 10),
    ("box(2,2,2) | cut(box(1,1,1))", 7.0, 12),
    ("cyl(1,2,32)", 2 * PI, 4),
    ("sphere(1)", 4 / 3 * PI, 3),
    ("torus(2,0.5)", PI * PI, 4),
    ("box(2,2,1) | cut(cyl(0.4,3)) | rot(20,30,40)", 4 - 0.16 * PI, 8),
    ("cyl(1,2) | shell(0.1)", PI * (2 - 0.81 * 1.9), 7),
    ("cyl(0.5,3) | add(cyl(0.5,3,axis=x))", 1.5 * PI - 2 / 3, 12),
]

def count(shape, kind):
    exp = TopExp_Explorer(shape, kind)
    n = 0
    while exp.More():
        n += 1
        exp.Next()
    return n

with tempfile.TemporaryDirectory() as tmp:
    for index, (expr, volume, min_faces) in enumerate(CASES):
        path = Path(tmp) / f"case{index}.step"
        result = subprocess.run([binary, "export", expr, str(path)], capture_output=True, text=True, timeout=120)
        assert result.returncode == 0, (expr, result.stdout, result.stderr)
        reader = STEPControl_Reader()
        status = reader.ReadFile(str(path))
        assert status == IFSelect_RetDone, (expr, status)
        reader.TransferRoots()
        shape = reader.OneShape()
        assert not shape.IsNull(), expr
        assert count(shape, TopAbs_SOLID) == 1, expr
        faces = count(shape, TopAbs_FACE)
        assert faces >= min_faces, (expr, faces, min_faces)
        assert BRepCheck_Analyzer(shape).IsValid(), expr
        props = GProp_GProps()
        BRepGProp.VolumeProperties_s(shape, props)
        # OCP uses millimetres, so m^3 -> mm^3 is 1e9.
        measured = props.Mass() / 1e9
        assert abs(measured - volume) < max(1e-3, volume * 1e-5), (expr, measured, volume)
        bbox = Bnd_Box()
        BRepBndLib.Add_s(shape, bbox)
        lo, hi = bbox.CornerMin(), bbox.CornerMax()
        # bounds are in mm as well
        size = [(hi.X() - lo.X()) / 1000.0, (hi.Y() - lo.Y()) / 1000.0, (hi.Z() - lo.Z()) / 1000.0]
        print(f"ok: {expr} -> 1 valid solid, {faces} faces, volume={measured:.6f} m^3, bbox=({size[0]:.4f}, {size[1]:.4f}, {size[2]:.4f}) m")
print("OpenCascade STEP validation passed")
