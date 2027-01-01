#!/usr/bin/env python3
"""Compare sculta-blood with Sculta: time, memory and size of the results.

    python3 scripts/bench.py ./sculta_blood path/to/sculta [path/to/sculta-3d]

The third argument is the npm package, to compare the WASM builds too. Prints
Markdown tables. Each run is a new process; the fastest of RUNS runs counts,
since other programs can only slow one down."""
import json, os, statistics, struct, subprocess, sys, tempfile, time
from pathlib import Path

RUNS = int(os.environ.get("RUNS", "7"))
LIMIT = 120
plate = lambda n: f"p = box({n * 2}, {n * 2}, 1) | cut(cyl(0.3, 3, segs=32), at=[(i*2-{n - 1}, j*2-{n - 1}, 0) for i in range({n}) for j in range({n})])"

# Family, parameter, script.
MODELS = [
    ("Démarrage", "`box(1)`", "p = box(1)"),
    *[("Plaque percée", f"{n * n} trous", plate(n)) for n in (4, 10, 20, 22, 50)],
    *[("Sphère moins sphère", f"segs={n}", f"p = sphere(1, segs={n}, rings={n // 2}) | cut(sphere(0.8, segs={n}, rings={n // 2}, at=(0.7, 0.1, 0.2)))") for n in (24, 48, 96, 256)],
    *[("Congé sur toutes les arêtes", f"segs={n}", f"p = box(4, 3, 2) | bevel(all, 0.3, segs={n})") for n in (1, 8, 32)],
    *[("Subdivision `subsurf`", f"niveau {n}", f"p = box(2, 3, 1) | subsurf({n})") for n in (2, 4, 6)],
    *[("Union lissée", f"voxel_size=3/{n}", f"p = box(2) | smooth_add(sphere(1, at=(1, 1, 1)), r=0.3, voxel_size={3 / n})") for n in (32, 64, 96)],
    *[("Engrenage percé", f"{n} dents", f"p = gear({n}, module=1, h=4) | cut(cyl(3, 9))") for n in (24, 120)],
    *[("Copies `inst`", f"{n} sphères", f"_s = sphere(0.4, segs=24, rings=12)\np = inst(_s, at=[(i, j, 0) for i in range({w}) for j in range({n // w})])") for n, w in ((100, 10), (500, 20), (2000, 50))],
]
# One part of fair size for formats and pictures.
SHAPE = plate(10)
FORMATS = ("glb", "stl", "3mf", "obj", "usdz", "step")


def run(command, folder):
    """Seconds, peak memory in MB, and the failure if any."""
    log = open(folder / "log", "w+")
    start = time.perf_counter()
    p = subprocess.Popen([str(c) for c in command], stdout=log, stderr=log)
    while True:
        pid, status, use = os.wait4(p.pid, os.WNOHANG)
        if pid:
            break
        if time.perf_counter() - start > LIMIT:
            p.kill()
            os.wait4(p.pid, 0)
            p.returncode = -9
            return None, None, f"plus de {LIMIT} s"
        time.sleep(0.0002)
    took = time.perf_counter() - start
    p.returncode = os.waitstatus_to_exitcode(status)
    log.seek(0)
    text = log.read().strip()
    peak = use.ru_maxrss / (1 << 20 if sys.platform == "darwin" else 1 << 10)
    return took, peak, "" if p.returncode == 0 else (text or "échec")


def measure(command, folder, out):
    times, peaks = [], []
    for _ in range(RUNS):
        out.unlink(missing_ok=True)
        took, peak, why = run(command, folder)
        if why:
            return {"why": why}
        times.append(took)
        peaks.append(peak)
        if took > 5 and len(times) >= 3:
            break
    return {"s": min(times), "mb": statistics.median(peaks), "bytes": out.stat().st_size, "why": ""}


def glb_facts(path):
    """Triangles and volume of a GLB file, node transforms being moves only."""
    b = path.read_bytes()
    n = struct.unpack_from("<I", b, 12)[0]
    doc, data = json.loads(b[20:20 + n]), b[28 + n:]

    def numbers(i):
        a = doc["accessors"][i]
        v = doc["bufferViews"][a["bufferView"]]
        kind, size = {5121: ("B", 1), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}[a["componentType"]]
        wide = {"SCALAR": 1, "VEC3": 3}[a["type"]]
        at, step = v.get("byteOffset", 0) + a.get("byteOffset", 0), v.get("byteStride", size * wide)
        return [struct.unpack_from(f"<{wide}{kind}", data, at + k * step) for k in range(a["count"])]

    faces, volume = 0, 0.0
    for node in doc["nodes"]:
        if "mesh" not in node:
            continue
        for q in doc["meshes"][node["mesh"]]["primitives"]:
            p, ids = numbers(q["attributes"]["POSITION"]), [i[0] for i in numbers(q["indices"])]
            for k in range(0, len(ids), 3):
                (ax, ay, az), (bx, by, bz), (cx, cy, cz) = p[ids[k]], p[ids[k + 1]], p[ids[k + 2]]
                volume += ax * (by * cz - bz * cy) + ay * (bz * cx - bx * cz) + az * (bx * cy - by * cx)
            faces += len(ids) // 3
    return faces, volume / 6


def shown(r, key):
    if r["why"]:
        return "refusé" if key == "s" else "–"
    if key == "s":
        return f"{r['s'] * 1000:.0f} ms" if r["s"] < 10 else f"{r['s']:.1f} s"
    if key == "mb":
        return f"{r['mb']:.0f} Mo"
    return f"{r['bytes'] / 1000:.0f} ko" if r["bytes"] >= 10000 else f"{r['bytes'] / 1000:.1f} ko"


def table(head, rows):
    print("| " + " | ".join(head) + " |\n|" + "---|" * len(head))
    for r in rows:
        print("| " + " | ".join(r) + " |")
    print(flush=True)


def main():
    ours, theirs = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    package = Path(sys.argv[3]).resolve() if len(sys.argv) > 3 else None
    wasm = Path(__file__).resolve().parent.parent / "wasm" / "sculta.mjs"
    failures = []
    with tempfile.TemporaryDirectory() as t:
        root = Path(t)
        script = root / "s.sculta"

        def pair(a, b, ext):
            """Both programs on the same script, one after the other."""
            x, y = measure(a, root, root / f"a.{ext}"), measure(b, root, root / f"b.{ext}")
            for who, r in (("sculta-blood", x), ("Sculta", y)):
                if r["why"]:
                    failures.append((script.read_text(), who, r["why"].splitlines()[0]))
            return x, y

        rows = []
        for family, setting, code in MODELS:
            script.write_text(code + "\n")
            x, y = pair([ours, "export", script, root / "a.glb"], [theirs, "eval", "--out", root / "b.glb", script], "glb")
            fa = fb = None
            if not x["why"]:
                fa = glb_facts(root / "a.glb")
            if not y["why"]:
                fb = glb_facts(root / "b.glb")
            gap = f"{abs(fa[1] / fb[1] - 1) * 100:.2f} %" if fa and fb else "–"
            count = lambda f: f"{f[0]:,}".replace(",", " ") if f else "–"
            rows.append([family, setting, shown(x, "s"), shown(y, "s"), shown(x, "mb"), shown(y, "mb"), count(fa), count(fb), gap])
        table(["Modèle", "Réglage", "Temps blood", "Temps Sculta", "Mémoire blood", "Mémoire Sculta", "Triangles blood", "Triangles Sculta", "Écart de volume"], rows)

        script.write_text(SHAPE + "\n")
        rows = []
        for ext in FORMATS:
            x, y = pair([ours, "export", script, root / f"a.{ext}"], [theirs, "eval", "--out", root / f"b.{ext}", script], ext)
            rows.append([ext.upper()] + [shown(r, k) for k in ("s", "bytes") for r in (x, y)])
        table(["Format", "Temps blood", "Temps Sculta", "Fichier blood", "Fichier Sculta"], rows)

        rows = []
        for size in (512, 1024, 2048):
            x, y = pair([ours, "render", script, root / "a.png", "--view", "iso", "--size", f"{size}x{size}"], [theirs, "render", "--out", root / "b.png", "--view", "iso", "--size", size, script], "png")
            z = measure([ours, "gpu", script, root / "c.png", "--view", "iso", "--size", f"{size}x{size}"], root, root / "c.png")
            rows.append([f"{size} × {size}"] + [shown(r, k) for k in ("s", "mb") for r in (x, z, y)])
        table(["Image", "Temps `render`", "Temps `gpu`", "Temps Sculta", "Mémoire `render`", "Mémoire `gpu`", "Mémoire Sculta"], rows)

        if package:
            js = root / "w.mjs"
            js.write_text(f"""import {{ readFileSync, writeFileSync }} from "node:fs";
const [who, script, out] = process.argv.slice(2);
const code = readFileSync(script, "utf8");
if (who === "blood") {{
  const {{ loadSculta }} = await import({json.dumps(str(wasm))});
  const s = await loadSculta(readFileSync({json.dumps(str(wasm.parent.parent / "dist" / "sculta_blood.wasm"))}));
  writeFileSync(out, s.exportMesh(code, "glb"));
}} else {{
  const {{ exportMesh }} = await import({json.dumps(str(package / "lib" / "index.mjs"))});
  writeFileSync(out, await exportMesh(code, "glb"));
}}
""")
            rows = []
            for family, setting, code in MODELS:
                if (family, setting) not in [("Démarrage", "`box(1)`"), ("Plaque percée", "100 trous"), ("Plaque percée", "400 trous"), ("Sphère moins sphère", "segs=48"), ("Union lissée", "voxel_size=3/64")]:
                    continue
                script.write_text(code + "\n")
                x, y = pair(["node", js, "blood", script, root / "a.glb"], ["node", js, "sculta", script, root / "b.glb"], "glb")
                rows.append([family, setting] + [shown(r, k) for k in ("s", "mb") for r in (x, y)])
            table(["Modèle (WASM, Node)", "Réglage", "Temps blood", "Temps Sculta", "Mémoire blood", "Mémoire Sculta"], rows)
    for code, who, why in failures:
        print(f"{who}: {why[:200]}  <- {" ; ".join(code.split(chr(10)))[:110]}", file=sys.stderr)


main()
