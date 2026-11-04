// The page's harness hooks (Engine/Platforms/Wasm/Build/Tools/web reads them). A classic script: its top-level names are shared
// with the page's other scripts, which index.html loads in order (wasm-harness, wasm-compat, wasm-play, wasm-loader).
// Markers (PLAN.md 2.10; POL-10 owns the contract): 'UE_RUN BOOT <phase> <ms>' for the phases the page owns (page,
// wasm_compiled, runtime_ready), ms since navigation start. 'FNAD_BOOT <phase> <ms> t=<ms>' is printed too, for one release.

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
    console.log('FNAD_BOOT ' + BOOT_PHASES[name] + ' ' + timings[name] + ' t=' + timings[name]);
  }
};

// The engine prints its boot markers against the page's clock: the loader appends these to the UE command line
// (wasm-loader.js: args.concat(window.__harness.ueArgs))
window.__harness.ueArgs = ['-UERunTimeOrigin=' + performance.timeOrigin.toFixed(3)];

// wasm_compiled: when the game's module (the first one over 1 MB) finishes compiling, whichever API Emscripten uses
(() => {
  const big = (source) => source && (source.byteLength > (1 << 20) || source instanceof Response || source instanceof Promise);
  for (const name of ['instantiateStreaming', 'compileStreaming', 'instantiate', 'compile']) {
    const original = WebAssembly[name];
    if (!original) continue;
    WebAssembly[name] = function (source, ...rest) {
      const result = original.call(this, source, ...rest);
      if (big(source) && result && result.then) result.then(() => mark('wasm_compiled'), () => {});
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
