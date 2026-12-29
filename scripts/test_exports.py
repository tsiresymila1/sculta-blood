#!/usr/bin/env python3
"""Exercise exported files through the CLI using only the Python standard library."""
import json
import re
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile
from collections import Counter
from pathlib import Path

binary = str(Path(sys.argv[1] if len(sys.argv) > 1 else "./sculta_blood").resolve())
expr = "box(2,2,2) | cut(box(1,1,4))"

def run(*args, succeeds=True):
    result = subprocess.run([binary, *map(str, args)], capture_output=True, text=True, timeout=90)
    assert (result.returncode == 0) == succeeds, (args, result.stdout, result.stderr)
    return result

def check_edges(triangles):
    edges = Counter((tri[i], tri[(i + 1) % 3]) for tri in triangles for i in range(3))
    assert edges and all(a != b and count == 1 and edges[b, a] == 1
                         for (a, b), count in edges.items())

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    run("validate", expr)
    for ext in ("obj", "stl", "step", "glb", "3mf"):
        path = root / ("part." + ext)
        run("export", expr, path)
        assert path.stat().st_size > 0
    obj = (root / "part.obj").read_text()
    assert any(line.startswith("f ") for line in obj.splitlines())
    stl = (root / "part.stl").read_text()
    assert stl.count("facet normal") == stl.count("endfacet") > 0
    step = (root / "part.step").read_text()
    ids = re.findall(r"^#(\d+)=", step, re.M)
    refs = re.findall(r"#(\d+)", step)
    assert len(ids) == len(set(ids)) and set(refs) <= set(ids)
    assert "FACETED_BREP(" in step and "FACE_SURFACE(" in step
    glb = (root / "part.glb").read_bytes()
    magic, version, size, json_len, kind = struct.unpack_from("<4sIIII", glb)
    assert (magic, version, size, kind) == (b"glTF", 2, len(glb), 0x4E4F534A)
    doc = json.loads(glb[20:20 + json_len])
    assert doc["accessors"][0]["min"] == [-1, -1, -1]
    assert doc["accessors"][0]["max"] == [1, 1, 1]
    # This model exceeds the old fixed-size 3MF XML buffer.
    large = root / "large.3mf"
    run("export", "cyl(1,2,512)", large)
    with zipfile.ZipFile(large) as archive:
        assert archive.testzip() is None
        xml = archive.read("3D/3dmodel.model")
        assert len(xml) > 65536
        model = ET.fromstring(xml)
    ns = {"m": "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"}
    vertices = model.findall(".//m:vertex", ns)
    triangles = [tuple(int(t.attrib[k]) for k in ("v1", "v2", "v3"))
                 for t in model.findall(".//m:triangle", ns)]
    assert len(triangles) == 2048 and all(max(t) < len(vertices) for t in triangles)
    check_edges(triangles)
    # A cavity has two shells and cannot be represented by this STEP writer.
    run("export", "box(2,2,2) | cut(box(1,1,1))", root / "cavity.step", succeeds=False)
print("Export integration tests passed")
