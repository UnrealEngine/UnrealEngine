// The page's harness hooks (Engine/Platforms/Wasm/Build/Tools/web reads them). A classic script: its top-level names are shared
// with the page's other scripts, which index.html loads in order (wasm-harness, wasm-compat, wasm-play, wasm-loader).
// Markers: 'UE_RUN BOOT <phase> <ms>' for the phases the page owns (page,
// wasm_compiled, runtime_ready), ms since navigation start.

// Load timings: ms since navigation start, in window.__harness.timings (the harness's result.json) and as LOADTIME lines
window.__harness = window.__harness || {};
const timings = window.__harness.timings = {};
const BOOT_PHASES = { page: 'page', wasm_compiled: 'wasm_compiled', runtime: 'runtime_ready' };
// marked(name): a promise of a mark, resolved at once when it is already set (wasm-loader.js holds the desktop tier's
// prefetch until wasm_compiled)
const markWaiters = {};
const marked = (name) => (name in timings ? Promise.resolve(timings[name])
  : new Promise((resolve) => { (markWaiters[name] = markWaiters[name] || []).push(resolve); }));
const mark = (name) => {
  if (name in timings) return;
  timings[name] = Math.round(performance.now());
  for (const resolve of markWaiters[name] || []) resolve(timings[name]);
  delete markWaiters[name];
  console.log('LOADTIME ' + name + ' ' + timings[name]);
  if (BOOT_PHASES[name]) {
    console.log('UE_RUN BOOT ' + BOOT_PHASES[name] + ' ' + timings[name]);
  }
};

// The engine prints its boot markers against the page's clock: the loader appends these to the UE command line
// (wasm-loader.js: args.concat(window.__harness.ueArgs))
window.__harness.ueArgs = ['-UERunTimeOrigin=' + performance.timeOrigin.toFixed(3)];

// wasm_compiled: when the game's module (the first one over 1 MB) finishes compiling, whichever API Emscripten uses.
// window.__harness.memory: the linear memory the game's module was instantiated with (a threaded build imports it, another
// exports it), for diagnostics that read the heap (wasm-memory.js); a reference only, nothing reads it on a normal load
(() => {
  const big = (source) => source && (source.byteLength > (1 << 20) || source instanceof Response || source instanceof Promise);
  const isMemory = (v) => typeof WebAssembly.Memory === 'function' && v instanceof WebAssembly.Memory;
  const keepMemory = (imports, result) => {
    if (window.__harness.memory) return;
    try {
      for (const space of Object.values(imports || {})) {
        if (space && typeof space === 'object' && isMemory(space.memory)) { window.__harness.memory = space.memory; return; }
      }
      const instance = result && (result.instance || result);
      const exported = instance && instance.exports && instance.exports.memory;
      if (isMemory(exported)) window.__harness.memory = exported;
    } catch (e) { /* not the game's module */ }
  };
  for (const name of ['instantiateStreaming', 'compileStreaming', 'instantiate', 'compile']) {
    const original = WebAssembly[name];
    if (!original) continue;
    WebAssembly[name] = function (source, ...rest) {
      const result = original.call(this, source, ...rest);
      if (big(source) && result && result.then) result.then(() => mark('wasm_compiled'), () => {});
      if (name.startsWith('instantiate') && result && result.then) result.then((r) => keepMemory(rest[0], r), () => {});
      return result;
    };
  }
})();

// ?ue-session=1 (UAT's BuildCookRun -run, which the editor's Launch On runs): one request held open to the engine's web server
// for the page's lifetime; the server stops a few seconds after the last one closes (serve.py --exit-after-session), so the
// run ends with the tab. An EventSource needs no page timers, which browsers throttle in background tabs.
if (query.get('ue-session') === '1' && window.EventSource) {
  try { window.__harness.session = new EventSource('__ue/session'); } catch (e) {}
}
