// JavaScript API for dist/sculta_blood.wasm. Works in browsers, Node and
// workers without dependencies.
//
//   const sculta = await loadSculta(await fetch("sculta_blood.wasm"));
//   const report = sculta.inspect("a = box(1) | cut(cyl(0.2, 2))");
//   const glb = sculta.exportMesh("a = box(1)", "glb");      // Uint8Array
//   // Files used by load() and texture= are passed as { path: bytes }.
//   const png = sculta.renderPng("a = box(1)", { width: 640, height: 480 });

class Exit extends Error {
  constructor(code) { super(`exit ${code}`); this.code = code; }
}

function runModule(module, input) {
  let memory;
  let read = 0;
  const out = { 1: [], 2: [] };
  const view = () => new DataView(memory.buffer);
  const bytes = () => new Uint8Array(memory.buffer);
  // Calls the program does not need report ENOSYS (52).
  const wasi = new Proxy({
    fd_write(fd, iovs, count, written) {
      let total = 0;
      for (let i = 0; i < count; i++) {
        const at = view().getUint32(iovs + i * 8, true);
        const len = view().getUint32(iovs + i * 8 + 4, true);
        out[fd]?.push(bytes().slice(at, at + len));
        total += len;
      }
      view().setUint32(written, total, true);
      return 0;
    },
    fd_read(fd, iovs, count, got) {
      let total = 0;
      for (let i = 0; i < count; i++) {
        const at = view().getUint32(iovs + i * 8, true);
        const len = view().getUint32(iovs + i * 8 + 4, true);
        const part = fd === 0 ? input.subarray(read, read + len) : new Uint8Array(0);
        bytes().set(part, at);
        read += part.length;
        total += part.length;
      }
      view().setUint32(got, total, true);
      return 0;
    },
    fd_fdstat_get(fd, at) {
      bytes().fill(0, at, at + 24);
      view().setUint8(at, fd <= 2 ? 2 : 0);
      view().setBigUint64(at + 8, 0xffffffffn, true);
      return fd <= 2 ? 0 : 8;
    },
    args_sizes_get(n, size) { view().setUint32(n, 0, true); view().setUint32(size, 0, true); return 0; },
    args_get() { return 0; },
    environ_sizes_get(n, size) { view().setUint32(n, 0, true); view().setUint32(size, 0, true); return 0; },
    environ_get() { return 0; },
    clock_time_get(_id, _precision, at) { view().setBigUint64(at, BigInt(Date.now()) * 1000000n, true); return 0; },
    random_get(at, len) { crypto.getRandomValues(bytes().subarray(at, at + len)); return 0; },
    fd_close() { return 0; },
    sched_yield() { return 0; },
    proc_exit(code) { throw new Exit(code); },
  }, { get: (known, name) => known[name] ?? (() => 52) });

  const instance = new WebAssembly.Instance(module, { wasi_snapshot_preview1: wasi });
  memory = instance.exports.memory;
  let code = 0;
  try {
    code = instance.exports._start() ?? 0;
  } catch (e) {
    if (!(e instanceof Exit)) throw e;
    code = e.code;
  }
  const join = (parts) => {
    const all = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
    let at = 0;
    for (const p of parts) { all.set(p, at); at += p.length; }
    return all;
  };
  if (code !== 0) throw new Error(new TextDecoder().decode(join(out[2])).trim() || `sculta failed with code ${code}`);
  return join(out[1]);
}

/** Load the module from bytes, a Response, or a compiled WebAssembly.Module. */
export async function loadSculta(source) {
  const module = source instanceof WebAssembly.Module
    ? source
    : await WebAssembly.compile(typeof source.arrayBuffer === "function" ? await source.arrayBuffer() : source);
  const base64 = (data) => {
    let s = "";
    for (let i = 0; i < data.length; i += 8192) s += String.fromCharCode(...data.subarray(i, i + 8192));
    return btoa(s);
  };
  const ask = ({ files = {}, ...request }) => runModule(module, new TextEncoder().encode(JSON.stringify({
    ...request,
    files: Object.entries(files).map(([path, data]) => ({ path, data: base64(new Uint8Array(data)) })),
  })));
  const text = (request) => new TextDecoder().decode(ask(request));
  return {
    /** Language reference. Every call takes `dialect: "compact"` for Sculta-DSL scripts. */
    spec: ({ dialect } = {}) => text({ output: "spec", dialect }),
    /** One line per part: topology, volume, size. Throws on script errors. */
    inspect: (script, { files, dialect } = {}) => text({ script, files, dialect, output: "inspect" }),
    /** Findings, one per line; empty when there are none. */
    lint: (script, { files, dialect } = {}) => text({ script, files, dialect, output: "lint" }),
    /** format: glb, gltf, usdz, usda, fbx, dae, x3d, wrl, obj, stl, 3mf, amf, step, vox, ply, off, dxf or svg. `all: false` keeps the last part only. */
    exportMesh: (script, format, { all = true, files, dialect } = {}) => ask({ script, files, dialect, output: format, all }),
    /** PNG bytes. Options: width, height, samples, view, mode, all, files, dialect. */
    renderPng: (script, options = {}) => ask({ ...options, script, output: "png" }),
    /** Dimensioned blueprint as SVG text. */
    drawSvg: (script, { files, dialect } = {}) => text({ script, files, dialect, output: "svg" }),
  };
}
