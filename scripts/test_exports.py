#!/usr/bin/env python3
"""Exercise the CLI and its exported files using only the Python standard library."""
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
examples = Path(__file__).resolve().parent.parent / "examples"
expr = "box(2,2,2) | cut(box(1,1,4)) | mat(\"red\", color=(1, 0, 0))"


def run(*args, succeeds=True, stdin=None):
    result = subprocess.run([binary, *map(str, args)], capture_output=True, text=True, timeout=300, input=stdin)
    assert (result.returncode == 0) == succeeds, (args, result.stdout, result.stderr)
    return result


def check_edges(triangles):
    edges = Counter((t[i], t[(i + 1) % 3]) for t in triangles for i in range(3))
    assert edges and all(a != b and n == 1 and edges[b, a] == 1 for (a, b), n in edges.items())


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    assert "holes=1" in run("inspect", expr).stdout
    assert "holes=1" in run("inspect", "-", stdin=expr).stdout
    every = ("obj", "stl", "step", "glb", "gltf", "usdz", "usda", "fbx", "dae", "x3d", "wrl", "3mf", "amf", "vox", "ply", "off", "dxf", "svg")
    run("export", expr, *(root / f"part.{ext}" for ext in every))
    for ext in every:
        assert (root / f"part.{ext}").stat().st_size > 0

    # Meshes read back as the same solid.
    for ext in every[:-1]:
        if ext == "vox":
            continue
        assert re.search(r"closed=ok .*holes=1 volume=6 ", run("inspect", root / f"part.{ext}").stdout), ext

    assert "newmtl" in (root / "part.mtl").read_text()
    stl = (root / "part.stl").read_bytes()
    assert len(stl) == 84 + 50 * struct.unpack_from("<I", stl, 80)[0]
    step = (root / "part.step").read_text()
    ids = re.findall(r"^#(\d+)=", step, re.M)
    assert len(ids) == len(set(ids)) and set(re.findall(r"#(\d+)", step)) <= set(ids)
    assert "MANIFOLD_SOLID_BREP(" in step and "ADVANCED_FACE(" in step
    glb = (root / "part.glb").read_bytes()
    magic, version, size, json_len, kind = struct.unpack_from("<4sIIII", glb)
    assert (magic, version, size, kind) == (b"glTF", 2, len(glb), 0x4E4F534A)
    doc = json.loads(glb[20:20 + json_len])
    assert doc["accessors"][0]["min"] == [-1, -1, -1] and doc["accessors"][0]["max"] == [1, 1, 1]
    assert doc["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"] == [1, 0, 0, 1]

    large = root / "large.3mf"
    run("export", "cyl(1,2,512)", large)
    with zipfile.ZipFile(large) as archive:
        assert archive.testzip() is None
        model = ET.fromstring(archive.read("3D/3dmodel.model"))
    ns = {"m": "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"}
    vertices = model.findall(".//m:vertex", ns)
    triangles = [tuple(int(t.attrib[k]) for k in ("v1", "v2", "v3")) for t in model.findall(".//m:triangle", ns)]
    assert len(triangles) >= 2000 and all(max(t) < len(vertices) for t in triangles)
    check_edges(triangles)

    run("export", "box(2,2,2) | cut(box(1,1,1))", root / "cavity.step")
    assert "BREP_WITH_VOIDS" in (root / "cavity.step").read_text()

    note = run("export", "box(20,20,5) | cut(cyl(4,9)) | bevel(vertical,3,segs=6)", root / "exact.step").stderr
    exact = (root / "exact.step").read_text()
    assert not note and exact.count("CYLINDRICAL_SURFACE(") == 6 and "POLY_LOOP" not in exact

    # OBJ: the MTL names exactly the pictures written, for the exported parts only.
    textures = examples / "textures"
    paint = f'mat("m", texture="{textures}/bricks.jpg", rough_map="{textures}/bricks_rough.png")'
    run("export", f"a = box(1) | {paint}", root / "tex.obj")
    named = set(re.findall(r"^(?:map_\w+|norm) (.+)$", (root / "tex.mtl").read_text(), re.M))
    assert named == {"tex_tex0.jpg", "tex_rough1.png"} and all((root / n).exists() for n in named)
    run("export", f"a = box(1) | {paint}\nb = box(1)", root / "plain.obj")
    assert "map_" not in (root / "plain.mtl").read_text()
    run("inspect", 'box(1) | mat("m", texture="")')
    (root / "cut.jpg").write_bytes((textures / "bricks.jpg").read_bytes()[:40000])
    assert "damaged JPEG" in run("inspect", f'box(1) | mat("m", texture="{root}/cut.jpg")', succeeds=False).stderr
    # USDZ: stored entries whose contents start on 64-byte boundaries, scene first.
    run("export", examples / "textured.sculta", root / "scene.usdz", "--scene")
    with zipfile.ZipFile(root / "scene.usdz") as archive:
        assert archive.testzip() is None
        layer = archive.read("scene.usda").decode()
        assert archive.namelist()[0] == "scene.usda" and set(re.findall(r"@([^@]+)@", layer)) == set(archive.namelist()[1:])
        raw = (root / "scene.usdz").read_bytes()
        for info in archive.infolist():
            name, extra = struct.unpack_from("<HH", raw, info.header_offset + 26)
            assert info.compress_type == 0 and (info.header_offset + 30 + name + extra) % 64 == 0, info.filename

    # Drawings: exact arcs survive into STEP, and leftovers are reported.
    run("export", examples / "drawings.sculta", root / "plate.step", "--part", "plate")
    assert (root / "plate.step").read_text().count("CYLINDRICAL_SURFACE(") == 16
    (root / "logo.svg").write_text('<svg width="10mm" height="10mm"><rect width="5mm" height="5mm"/><image/></svg>')
    out = run("inspect", "-", stdin=f'units("mm")\na = load("{root}/logo.svg") | extrude2d(0, 2)').stdout
    assert "volume=50 " in out and "<image>, which was ignored" in out

    # Collada: every reference resolves, and pictures are written alongside.
    run("export", examples / "textured.sculta", root / "scene.dae", "--scene")
    tree = ET.parse(root / "scene.dae")
    known = {e.get("id") for e in tree.iter() if e.get("id")}
    refs = [e.get(k) for e in tree.iter() for k in ("source", "url", "target") if (e.get(k) or "").startswith("#")]
    assert refs and all(r[1:] in known for r in refs)
    ns = "{http://www.collada.org/2005/11/COLLADASchema}"
    pictures = [e.find(f"{ns}init_from").text for e in tree.iter(f"{ns}image")]
    assert pictures and all((root / p).exists() for p in pictures)

    # A STEP assembly opens as separate parts with --scene, as one without.
    run("export", "a = box(1)\nb = box(1, at=(3,0,0))", root / "two.step", "--scene")
    (root / "two.sculta").write_text('load_scene("two.step")')
    assert len(re.findall(r"closed=ok", run("inspect", root / "two.sculta").stdout)) == 2
    run("export", root / "two.step", root / "two.glb", "--scene")
    assert len(re.findall(r"closed=ok", run("inspect", root / "two.glb").stdout)) == 1
    assert len(re.findall(r"closed=ok", run("inspect", root / "two.glb", "--scene").stdout)) == 2
    (root / "two.sculta").write_text('a = box(9)\nload_scene(path="two.step")')
    assert len(re.findall(r"closed=ok", run("inspect", root / "two.sculta").stdout)) == 3

    # Files keep the access their owner chose; new ones are private.
    if sys.platform != "win32":
        kept = root / "kept.stl"
        run("export", "box(1)", kept)
        assert kept.stat().st_mode & 0o077 == 0
        kept.chmod(0o640)
        run("export", "box(2)", kept)
        assert kept.stat().st_mode & 0o777 == 0o640

    # Packed files made by other programs.
    for name in ("draco.glb", "meshopt.glb", "box.usdc"):
        out = run("inspect", examples / "formats" / name).stdout
        assert "closed=ok" in out and "volume=6 " in out, (name, out)
    assert "shells=1 holes=1" in run("inspect", f'text3d("O", height=1, depth=1, font="{examples}/formats/box.otf")').stdout

    # The compact dialect: by option, and by file name.
    assert "volume=6 " in run("inspect", "new a box 2 2 2\nsub a box 1 1 4", "--dialect", "compact").stdout
    assert re.search(r"plate: closed=ok .*holes=5", run("inspect", examples / "plate.dsl").stdout)
    assert "line 2: " in run("inspect", "new a box 1 1 1\nfly a", "--dialect", "compact", succeeds=False).stderr
    assert "bev ID" in run("spec", "--dialect", "compact").stdout

    # Text encodings, sections and voxels.
    run("export", expr, root / "text.stl", root / "text.ply", "--ascii")
    assert (root / "text.stl").read_text().startswith("solid ") and "format ascii" in (root / "text.ply").read_text()
    for name in ("text.stl", "text.ply"):
        assert "holes=1 volume=6 " in run("inspect", root / name).stdout
    run("export", expr, root / "cut.svg", root / "cut.dxf", "--section", "0")
    for name in ("cut.svg", "cut.dxf"):
        assert "holes=1" in run("inspect", root / name, "--extrude", "2").stdout
    run("export", expr, root / "cubes.vox", "--voxels", "8")
    assert "holes=1 volume=384 " in run("inspect", root / "cubes.vox").stdout
    for name in ("part.x3d", "part.amf"):
        ET.parse(root / name)
    doc = json.loads((root / "part.gltf").read_text())
    assert doc["buffers"][0]["uri"].startswith("data:application/octet-stream;base64,")

    # Materials and pictures beside a model come along; missing ones are named.
    for ext in ("obj", "x3d", "wrl", "usda", "dae"):
        run("export", f"a = box(1) | {paint}", root / f"link.{ext}")
        out = run("export", root / f"link.{ext}", root / "back.glb").stdout
        assert "not found" not in out and len((root / "back.glb").read_bytes()) > 80000, (ext, out)
    (root / "link_tex0.jpg").unlink()
    assert "link_tex0.jpg" in run("inspect", root / "link.obj").stdout

    # Scripts, tables and data from other files.
    (root / "lib.sculta").write_text("def peg(r) = cyl(r, 3)\n")
    (root / "t.csv").write_text("x,y\n0,0\n2,0\n")
    (root / "main.sculta").write_text('include("lib.sculta")\na = [box(1, at=(r[0], r[1], 0)) for r in load_csv("t.csv")] | cut(peg(0.2))\n')
    assert "shells=2 holes=1" in run("inspect", root / "main.sculta").stdout
    assert "cbore_hole" in run("spec", "--topic", "stdlib").stdout
    for mode in ("wire", "section"):
        run("render", expr, root / f"{mode}.png", "--mode", mode, "--size", "120x90")
    run("render", expr, root / "none2.png", "--mode", "xray", succeeds=False)

    # Every example evaluates, renders and exports.
    for script in sorted(examples.glob("*.sculta")):
        run("export", script, root / "scene.glb", "--scene")
        run("render", script, root / "scene.png", "--scene", "--size", "160x120")
        assert (root / "scene.png").read_bytes()[:4] == b"\x89PNG"

    # Parts left out are counted by name, whatever the number of copies.
    two = 'a = box(1)\nb = box(1) | inst(at=[(0,0,0), (3,0,0)], name="copy")'
    assert "1 more" in run("export", two, root / "last.glb").stderr
    assert "more" not in run("export", two, root / "all.glb", "--scene").stderr

    # A link is replaced by a private file, and its target stays as it was.
    if sys.platform != "win32":
        (root / "target.glb").write_bytes(b"old")
        (root / "target.glb").chmod(0o644)
        (root / "link.glb").symlink_to(root / "target.glb")
        run("export", expr, root / "link.glb")
        assert not (root / "link.glb").is_symlink() and (root / "link.glb").stat().st_mode & 0o777 == 0o600
        assert (root / "target.glb").read_bytes() == b"old"

    # Failures name the problem and write nothing.
    bad = run("export", "box(1) | shel(0.1)", root / "none.stl", succeeds=False)
    assert "did you mean 'shell'" in bad.stderr and not (root / "none.stl").exists()
    run("render", "box(1)", root / "none.png", "--view", "sideways", succeeds=False)
    run("frobnicate", "box(1)", succeeds=False)
print("Export integration tests passed")
