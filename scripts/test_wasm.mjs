// Exercise the JavaScript API: node scripts/test_wasm.mjs [file.wasm]
import assert from "node:assert/strict";
import { readFile, writeFile } from "node:fs/promises";
import { loadSculta } from "../wasm/sculta.mjs";

const s = await loadSculta(await readFile(process.argv[2] ?? new URL("../dist/sculta_blood.wasm", import.meta.url)));
const script = 'a = box(2, 2, 2) | cut(cyl(0.5, 3)) | mat("é", color=(0.8, 0.2, 0.1))';
assert.match(s.inspect(script), /closed=ok .*holes=1/);
assert.equal(new TextDecoder().decode(s.exportMesh(script, "glb").slice(0, 4)), "glTF");
const png = s.renderPng(script, { width: 160, height: 120 });
assert.deepEqual([...png.slice(1, 4)], [80, 78, 71]);
assert.match(s.drawSvg(script), /<svg/);
assert.match(s.spec(), /Primitives/);
assert.throws(() => s.inspect("a = nope(1)"), /line 1: unknown function 'nope'/);
const files = {
  "part.stl": s.exportMesh(script, "stl"),
  "t.jpg": await readFile(new URL("../examples/textures/bricks.jpg", import.meta.url)),
};
const loaded = 'b = load("part.stl") | mat("t", texture="t.jpg")';
assert.match(s.inspect(loaded, { files }), /closed=ok .*holes=1/);
assert.match(new TextDecoder("latin1").decode(s.exportMesh(loaded, "glb", { files })), /image\/jpeg/);
assert.match(s.inspect("new a box 2 2 2", { dialect: "compact" }), /volume=8 /);
assert.throws(() => s.inspect(loaded), /cannot read 'part.stl'/);
if (process.argv[3]) await writeFile(process.argv[3], png);
console.log("WASM API tests passed");
