// The page's WebGPU device and shader prewarm, made while the game downloads (wasm-loader.js hands the device to the engine).
//
// Chrome creates a WebGPU device, and later every shader module and pipeline, in its GPU process, which is idle while the
// game's files download. This script asks for the adapter and the device as soon as the compatibility check (wasm-compat.js)
// has picked the renderer tier, so the check's timed test draws never share the GPU with this work. It asks for the features
// and limits the engine's WebGPU RHI asks for on that tier (WebGPURHI, WebGPUDevice.cpp, FWebGPUDynamicRHI::Init: keep the two
// lists in step). The loader puts the device in Module.preinitializedWebGPUDevice before the engine starts. The RHI takes it
// when it has every feature and limit the RHI wants and otherwise requests its own device; either way it sends a
// 'ue-webgpu-device' event ({page: true|false, why}), and this script releases a device the engine did not take.
//
// The prewarm pack: when the stage has the tier's pack (<Project>/Content/WebGPUPrewarm-<shader format>.json, made by
// Build/Tools/web/prewarm_pack.py from captures and staged by UAT from the project's Build/Wasm/PipelinePrewarm folder), the
// page creates the pack's shader modules (a slice per frame: Chrome parses each on the thread that also presents the page),
// layouts and pipelines (asynchronously, those the RHI cannot wait for first, at most the pack's in-flight count until the
// engine takes the device, then the rest) on that device. The engine's identical creation calls get the objects already made;
// any other call goes to the browser unchanged. Objects are matched by their whole descriptor (shader text included), so a
// pack only ever saves work; a pack whose stamp (the game's code and the shader format) differs from the stage's is not used.
// A recook keeps its pack: the few shaders a recook changes simply miss.
//
// Query: ?prewarm=0 off; ?prewarm=device the device without the pack; ?prewarm=capture records the engine's creation calls on
// the device and writes OPFS logs/webgpu-capture.json ?prewarm_capture_s= seconds after the game is ready (default 8), for
// prewarm_pack.py. Firefox keeps it off until it has its own measurements (?prewarm=1 turns it on there).
// A classic script that index.html loads before wasm-loader.js. It logs PREWARM lines.
(() => {
  'use strict';
  const query = new URLSearchParams(location.search);
  const asked = query.get('prewarm') || '';
  const firefox = /firefox/i.test(navigator.userAgent);
  const now = () => Math.round(performance.now());
  const say = (what, data) => console.log('PREWARM ' + what + (data === undefined ? '' : ' ' + JSON.stringify(data)));
  const off = (why) => {
    say('off', { why });
    window.uePrewarm = { mode: 'off', start: () => {}, device: () => Promise.resolve(null) };
  };
  if (asked === '0' || asked === 'off') return off('asked');
  if (firefox && !asked) return off('firefox');
  if (!navigator.gpu || typeof GPUAdapter === 'undefined' || typeof GPUDevice === 'undefined') return off('no WebGPU');
  const mode = asked === 'capture' ? 'capture' : asked === 'device' ? 'device' : 'replay';

  // The optional features the RHI asks for when the adapter has them: on both tiers, then those only the desktop tier asks for
  const FEATURES = ['float32-filterable', 'texture-formats-tier1', 'texture-compression-bc', 'texture-compression-bc-sliced-3d',
    'depth32float-stencil8', 'rg11b10ufloat-renderable', 'depth-clip-control', 'indirect-first-instance', 'bgra8unorm-storage',
    'timestamp-query'];
  const DESKTOP_FEATURES = ['subgroups', 'clip-distances', 'texture-formats-tier2', 'dual-source-blending', 'float32-blendable'];
  // The limits the RHI raises to the adapter's values: on both tiers, then the desktop tier's
  const LIMITS = ['maxSampledTexturesPerShaderStage', 'maxStorageBuffersPerShaderStage', 'maxColorAttachments', 'maxBufferSize',
    'maxStorageBufferBindingSize', 'maxTextureDimension2D', 'maxTextureDimension1D', 'maxTextureArrayLayers',
    'maxUniformBuffersPerShaderStage', 'maxSamplersPerShaderStage', 'maxVertexAttributes', 'maxInterStageShaderVariables',
    'maxComputeWorkgroupStorageSize', 'maxComputeInvocationsPerWorkgroup', 'maxComputeWorkgroupSizeX', 'maxComputeWorkgroupSizeY',
    'maxComputeWorkgroupSizeZ', 'maxBindingsPerBindGroup', 'maxColorAttachmentBytesPerSample'];
  const DESKTOP_LIMITS = ['maxStorageTexturesPerShaderStage'];
  // At least this many dynamic uniform buffers per pipeline layout (the RHI asks for max(adapter, 8))
  const MIN_DYNAMIC_UNIFORM_BUFFERS = 8;
  const FORMAT = { desktop: 'SF_WEBGPU_SM5', mobile: 'SF_WEBGPU_ES3_1' };
  const PLATFORM = { desktop: 'SP_WEBGPU_SM5', mobile: 'SP_WEBGPU_ES3_1' };

  const marks = { script: now() };
  let device = null;
  let handed = false;           // the loader gave the device to the engine's script
  let taken = false;            // the engine's RHI took it: the in-flight cap goes
  let released = false;
  let dropped = false;          // the maps are cleared: every call goes to the browser
  let kickTaken = null;
  const takenKick = new Promise((resolve) => { kickTaken = resolve; });

  // The tier from the start arguments the compat check picked, or from the link's own ?args=; unknown asks for both tiers'
  // features and limits (the RHI takes a device with more than it wants) and uses no pack
  const tierOf = (args) => {
    const all = (args || []).concat((query.get('args') || '').split(' '));
    return all.includes('-WebGPUSM5') ? 'desktop' : all.includes('-WebGPUNoSM5') ? 'mobile' : 'both';
  };

  // ---- the pack: its listing entry and its stamp ----
  // The listing (sw.js's list, which the loader reads too) names the staged packs and gives every file's sha1
  const listing = fetch('wasm-cache.json', { cache: 'no-cache' }).then((r) => (r.ok ? r.json() : []), () => []).catch(() => [])
    .then((l) => (Array.isArray(l) ? l : []));
  const packEntry = (entries, tier) => entries.find((e) => e && typeof e.url === 'string' && e.url.endsWith('/Content/WebGPUPrewarm-' + FORMAT[tier] + '.json'));
  // The stamp prewarm_pack.py writes: sha1 over sorted lines. With the game binary's code hash in the listing ("code": the
  // binary's sections other than its data, which holds the build time, so two builds of one source agree), the lines are the
  // shader format and that hash: the code decides every descriptor the page reproduces, and descriptor matching absorbs the
  // shaders a recook changes. A listing without it (an older stage) falls back to the files' sha1: the game binaries and the
  // tier's shader libraries and global shader map, plus the containers' tables of contents for a tier whose libraries are
  // inside the containers
  const isShaderFile = (url, tier) => (/\/ShaderArchive-[^/]+\.ushaderbytecode$/.test(url) && url.includes('-' + FORMAT[tier] + '-'))
    || url.endsWith('GlobalShaderCache-' + PLATFORM[tier] + '.bin');
  const stampFiles = (entries, tier) => {
    const binaries = entries.filter((e) => e && typeof e.url === 'string' && /\/Binaries\/Wasm\/[^/]+\.wasm$/.test(e.url));
    if (binaries.length && binaries.every((e) => typeof e.code === 'string' && e.code)) {
      return ['format ' + FORMAT[tier]].concat(binaries.map((e) => 'code ' + e.code)).sort();
    }
    const listed = entries.filter((e) => e && typeof e.url === 'string' && e.sha1);
    const looseLibraries = listed.some((e) => /\/ShaderArchive-[^/]+\.ushaderbytecode$/.test(e.url) && e.url.includes('-' + FORMAT[tier] + '-'));
    return listed.filter((e) => /\/Binaries\/Wasm\/[^/]+\.wasm$/.test(e.url) || isShaderFile(e.url, tier)
      || (!looseLibraries && /\/Content\/Paks\/[^/]+\.utoc$/.test(e.url)))
      .map((e) => e.url + ' ' + e.sha1).sort();
  };
  async function stampOf(entries, tier) {
    const text = stampFiles(entries, tier).join('\n');
    const digest = await crypto.subtle.digest('SHA-1', new TextEncoder().encode(text));
    return Array.from(new Uint8Array(digest)).map((b) => b.toString(16).padStart(2, '0')).join('');
  }
  const packFetches = new Map();
  const fetchPack = (tier, entries) => {
    if (!packFetches.has(tier)) {
      const entry = packEntry(entries, tier);
      packFetches.set(tier, entry ? { url: entry.url, response: fetch(entry.url).catch(() => null) } : { url: '', response: Promise.resolve(null) });
    }
    return packFetches.get(tier);
  };
  // Fetching does not disturb the compat check's timed draws (only creating would): a stage with one pack, or a link that
  // names the tier, starts its pack's fetch at once
  if (mode === 'replay') {
    listing.then((entries) => {
      const tiers = ['desktop', 'mobile'].filter((t) => packEntry(entries, t));
      const named = query.get('tier') === 'desktop' || (query.get('args') || '').includes('-WebGPUSM5') ? 'desktop'
        : query.get('tier') === 'mobile' || (query.get('args') || '').includes('-WebGPUNoSM5') ? 'mobile' : '';
      const early = tiers.length === 1 ? tiers[0] : (named && tiers.includes(named) ? named : '');
      if (early) { marks.pack_early = early; fetchPack(early, entries); }
    });
  }

  // ---- canonical descriptors: GPU objects become {"$": id}, labels and undefined fields drop, keys sort ----
  const ids = new WeakMap();
  let unknown = 0;
  const isGpuObject = (v) => v && typeof v === 'object' && !Array.isArray(v) && v.constructor && /^GPU/.test(v.constructor.name || '');
  function ser(v) {
    if (v === null || typeof v !== 'object') return v;
    if (ids.has(v)) return { $: ids.get(v) };
    if (Array.isArray(v)) return v.map(ser);
    if (ArrayBuffer.isView(v)) return Array.from(v);
    if (isGpuObject(v)) { const id = 'u' + (++unknown); ids.set(v, id); return { $: id }; }
    const out = {};
    for (const k of Object.keys(v).sort()) {
      if (k === 'label' || v[k] === undefined || typeof v[k] === 'function') continue;
      out[k] = ser(v[k]);
    }
    return out;
  }
  const keyOf = (desc) => JSON.stringify(ser(desc || {}));
  // The creation calls: [method, kind, async]
  const KINDS = [['createShaderModule', 'module', false], ['createBindGroupLayout', 'bgl', false], ['createPipelineLayout', 'layout', false],
    ['createRenderPipeline', 'render', false], ['createRenderPipelineAsync', 'render', true], ['createComputePipeline', 'compute', false],
    ['createComputePipelineAsync', 'compute', true]];
  const PREFIX = { module: 'm', bgl: 'b', layout: 'l', render: 'r', compute: 'c' };
  const proto = GPUDevice.prototype;

  // ---- the device ----
  async function createDevice(tier) {
    const adapter = await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' });
    if (!adapter) { say('no_adapter'); return null; }
    const desktop = tier !== 'mobile';
    const requiredFeatures = FEATURES.concat(desktop ? DESKTOP_FEATURES : []).filter((f) => adapter.features.has(f));
    const requiredLimits = {};
    for (const k of LIMITS.concat(desktop ? DESKTOP_LIMITS : [])) {
      if (typeof adapter.limits[k] === 'number') requiredLimits[k] = adapter.limits[k];
    }
    const dynamic = adapter.limits.maxDynamicUniformBuffersPerPipelineLayout;
    if (typeof dynamic === 'number') requiredLimits.maxDynamicUniformBuffersPerPipelineLayout = Math.max(dynamic, MIN_DYNAMIC_UNIFORM_BUFFERS);
    const made = await adapter.requestDevice({ label: 'UnrealEngine', requiredFeatures, requiredLimits });
    marks.device = now();
    say('device', { tier, t: marks.device, after_pick_ms: marks.device - marks.pick, features: requiredFeatures.length });
    return made;
  }

  // ================================ capture ================================
  const capture = { calls: [], keys: new Map(), counts: {} };
  function captureOn(dev) {
    for (const [method, kind, isAsync] of KINDS) {
      const fn = proto[method];
      if (typeof fn !== 'function') continue;
      dev[method] = function (desc) {
        const t = now();
        const result = fn.call(this, desc);
        const key = keyOf(desc);
        const seen = capture.keys.get(kind + key);
        const id = seen || PREFIX[kind] + capture.keys.size;
        if (!seen) capture.keys.set(kind + key, id);
        capture.counts[kind] = (capture.counts[kind] || 0) + 1;
        const call = { t, kind, id, async: isAsync };
        if (seen) call.dup = true; else call.desc = JSON.parse(key);
        if (desc && desc.label) call.label = String(desc.label);
        capture.calls.push(call);
        const keep = (obj) => { if (obj && typeof obj === 'object' && !ids.has(obj)) ids.set(obj, id); return obj; };
        if (isAsync) return result.then((obj) => { call.done = now(); return keep(obj); }, (e) => { call.error = String(e && e.message || e); throw e; });
        return keep(result);
      };
    }
    let written = false;
    async function write(why) {
      if (written) return;
      written = true;
      const out = { version: 1, why, href: location.href, ua: navigator.userAgent, at: new Date().toISOString(), marks,
        tier: marks.tier, format: FORMAT[marks.tier] || '', stamp: marks.stamp || '', canvas_format: navigator.gpu.getPreferredCanvasFormat(),
        counts: capture.counts, calls: capture.calls };
      const text = JSON.stringify(out);
      say('capture', { why, calls: out.calls.length, counts: out.counts, bytes: text.length, engine_took_device: !!marks.engine_page });
      try {
        const root = await navigator.storage.getDirectory();
        const dir = await root.getDirectoryHandle('logs', { create: true });
        const file = await dir.getFileHandle('webgpu-capture.json', { create: true });
        const w = await file.createWritable();
        await w.write(text);
        await w.close();
        say('capture_written', { path: 'logs/webgpu-capture.json' });
      } catch (e) {
        say('capture_write_failed', { error: String(e && e.message || e) });
      }
    }
    const delay = Math.max(1, Number(query.get('prewarm_capture_s')) || 8) * 1000;
    window.addEventListener('ue-ready', () => { marks.ready = now(); setTimeout(() => write('ready'), delay); }, { once: true });
    setTimeout(() => write('timeout 120 s'), 120000);
  }

  // ================================ replay ================================
  const stats = { module: [0, 0, 0], bgl: [0, 0, 0], layout: [0, 0, 0], render: [0, 0, 0], compute: [0, 0, 0] };   // hits, misses, late
  const misses = [];
  const kept = { module: new Map(), bgl: new Map(), layout: new Map(), render: new Map(), compute: new Map() };
  const byId = new Map();
  const failures = [];
  const progress = { modules: 0, module_kb: 0, layouts: 0, pipelines: 0, pipelines_ready: 0, pipeline_errors: 0, twins: 0 };
  const resolveRef = (v) => {
    if (v === null || typeof v !== 'object') return v;
    if (Array.isArray(v)) return v.map(resolveRef);
    if (typeof v.$ === 'string' && Object.keys(v).length === 1) {
      const o = byId.get(v.$);
      if (!o) throw new Error('unknown ref ' + v.$);
      return o;
    }
    const out = {};
    for (const k of Object.keys(v)) out[k] = resolveRef(v[k]);
    return out;
  };
  // The next animation frame, or 16 ms in a hidden tab (whose frames stop)
  const nextFrame = () => new Promise((resolve) => {
    let done = false;
    const go = () => { if (!done) { done = true; resolve(); } };
    requestAnimationFrame(go);
    setTimeout(go, 50);
  });

  function make(dev, kind, entry) {
    dev.pushErrorScope('validation');
    let obj = null;
    try { obj = proto[KINDS.find((k) => k[1] === kind)[0]].call(dev, resolveRef(entry.desc)); } catch (e) { failures.push({ id: entry.id, error: String(e && e.message || e) }); }
    dev.popErrorScope().then((err) => { if (err) failures.push({ id: entry.id, error: err.message }); }, () => {});
    if (!obj) return null;
    ids.set(obj, entry.id);
    byId.set(entry.id, obj);
    kept[kind].set(JSON.stringify(entry.desc), { obj, ready: true });
    return obj;
  }

  // A pipeline recorded against the capture's canvas format also gets a twin for this browser's canvas format when the two
  // differ (bgra8unorm on Windows and macOS, rgba8unorm on Linux and Android), since the back buffer takes the canvas format
  function twinOf(desc, from, to) {
    const targets = desc && desc.fragment && desc.fragment.targets;
    if (!from || !to || from === to || !Array.isArray(targets) || !targets.some((t) => t && t.format === from)) return null;
    const twin = JSON.parse(JSON.stringify(desc));
    for (const t of twin.fragment.targets) { if (t && t.format === from) t.format = to; }
    return twin;
  }

  // A pipeline the RHI cannot wait for while it compiles (prewarm_pack.py urgent: keep the two in step): compute (a dispatch is
  // never skipped), or render that writes depth or stencil (made synchronously at its draw)
  function urgent(p) {
    if (p.kind === 'compute') return true;
    const ds = (p.desc && p.desc.depthStencil) || {};
    if (ds.depthWriteEnabled) return true;
    const writeMask = ds.stencilWriteMask === undefined ? 0xFFFFFFFF : ds.stencilWriteMask;
    return writeMask !== 0 && ['stencilFront', 'stencilBack'].some((face) => {
      const ops = ds[face] || {};
      return ['failOp', 'depthFailOp', 'passOp'].some((k) => (ops[k] || 'keep') !== 'keep');
    });
  }

  // Return visits: once a load with this pack reached ready, the browser's caches hold most of its work. Each shader module
  // then comes from the cache unparsed, so a pipeline the cache misses parses its WGSL again inside its compile, and many such
  // compiles at once cost the browser's GPU process about twice the CPU each; a return visit keeps the in-flight cap after the
  // engine takes the device instead of releasing everything at once. ?prewarm_return=full|urgent|none picks what it replays
  const visitKey = (pack) => 'ue-prewarm:' + pack.format + ':' + pack.stamp;
  function visitOf(pack) {
    const asked = query.get('prewarm_return');
    let seen = false;
    try { seen = !!localStorage.getItem(visitKey(pack)); } catch (e) { seen = false; }
    return { seen, replay: ['full', 'urgent', 'none'].includes(asked) ? asked : 'full' };
  }

  async function replay(pack, dev, visit) {
    const budget = (pack.module_kb_per_frame || 128) * 1024;
    let spent = 0;
    for (const m of pack.modules || []) {
      if (dropped) return;
      const bytes = (m.desc && typeof m.desc.code === 'string') ? m.desc.code.length : 0;
      if (spent && spent + bytes > budget) { await nextFrame(); spent = 0; }
      if (make(dev, 'module', m)) { progress.modules++; progress.module_kb += Math.round(bytes / 1024); }
      spent += bytes;
    }
    marks.modules = now();
    for (const b of pack.bgls || []) { if (make(dev, 'bgl', b)) progress.layouts++; }
    for (const l of pack.layouts || []) { if (make(dev, 'layout', l)) progress.layouts++; }
    marks.layouts = now();
    say('modules', { modules: progress.modules, kb: progress.module_kb, layouts: progress.layouts, t: marks.modules });
    const canvas = navigator.gpu.getPreferredCanvasFormat();
    const queue = [];
    for (const p of pack.pipelines || []) {
      if (visit.replay === 'none' || (visit.replay === 'urgent' && !urgent(p))) continue;
      queue.push({ id: p.id, kind: p.kind, desc: p.desc });
      const twin = twinOf(p.desc, pack.canvas_format, canvas);
      if (twin) { queue.push({ id: p.id + 't', kind: p.kind, desc: twin }); progress.twins++; }
    }
    const inFlight = new Set();
    const cap = pack.in_flight || 16;
    while ((queue.length || inFlight.size) && !dropped) {
      while (queue.length && inFlight.size < (taken && !visit.seen ? Infinity : cap) && !dropped) {
        const p = queue.shift();
        const kind = p.kind === 'compute' ? 'compute' : 'render';
        let desc;
        try { desc = resolveRef(p.desc); } catch (e) { failures.push({ id: p.id, error: String(e.message) }); continue; }
        const entry = { obj: null, ready: false, failed: false, promise: null };
        const fn = kind === 'compute' ? proto.createComputePipelineAsync : proto.createRenderPipelineAsync;
        entry.promise = fn.call(dev, desc).then((obj) => {
          entry.obj = obj; entry.ready = true; ids.set(obj, p.id); byId.set(p.id, obj); progress.pipelines_ready++;
          return obj;
        }, (e) => { entry.failed = true; progress.pipeline_errors++; failures.push({ id: p.id, error: String(e && e.message || e) }); throw e; });
        entry.promise.catch(() => {});
        kept[kind].set(JSON.stringify(p.desc), entry);
        progress.pipelines++;
        const done = entry.promise.then(() => {}, () => {}).then(() => inFlight.delete(done));
        inFlight.add(done);
      }
      if (!inFlight.size) break;
      await (taken ? Promise.race(inFlight) : Promise.race([...inFlight, takenKick]));
    }
    marks.pipelines = now();
    say('pipelines', { made: progress.pipelines, ready: progress.pipelines_ready, errors: progress.pipeline_errors, twins: progress.twins,
      t: marks.pipelines, failures: failures.slice(0, 10) });
  }

  // The engine's creation calls on the page's device: the kept object when the pack made the same one
  function lookupOn(dev) {
    const label = (desc) => (desc && desc.label ? String(desc.label).slice(0, 80) : '');
    for (const [method, kind, isAsync] of KINDS) {
      const fn = proto[method];
      if (typeof fn !== 'function') continue;
      dev[method] = function (desc) {
        if (dropped) return fn.call(this, desc);
        const key = keyOf(desc);
        const k = kept[kind].get(key);
        if (k && !k.failed && (isAsync || k.ready)) {
          stats[kind][0]++;
          if (isAsync) return k.ready ? Promise.resolve(k.obj) : k.promise.catch(() => fn.call(this, desc));
          return k.obj;
        }
        stats[kind][1]++;
        if (k) stats[kind][2]++;   // a synchronous call for a pipeline the pack is still compiling: late, not absent
        if (misses.length < 10) misses.push({ kind, label: label(desc), pending: !!k, key: key.length > 300 ? key.slice(0, 300) + '...' : key });
        const result = fn.call(this, desc);
        const keep = (obj) => { if (obj && typeof obj === 'object' && !ids.has(obj)) ids.set(obj, 'g' + (++unknown)); return obj; };
        return isAsync ? result.then(keep) : keep(result);
      };
    }
  }
  const summary = (why) => ({ why, t: now(), marks,
    hits: Object.fromEntries(Object.entries(stats).map(([k, v]) => [k, { hit: v[0], miss: v[1], late: v[2] }])),
    made: progress, failures: failures.length, misses });
  function drop(why) {
    if (dropped) return;
    say('drop', summary(why));
    dropped = true;
    for (const m of Object.values(kept)) m.clear();
    byId.clear();
  }

  // ---- start (wasm-loader.js, as soon as it has the compat check's start-argument promise) ----
  let creating = null;
  async function begin(startArgs) {
    let args = [];
    try { args = (await startArgs) || []; } catch (e) { args = []; }
    marks.pick = now();
    const tier = tierOf(args);
    marks.tier = tier;
    let pack = null;
    if (mode === 'replay' && tier !== 'both') {
      const entries = await listing;
      const { url, response: pending } = fetchPack(tier, entries);
      const response = await pending;
      if (!url) say('no_pack', { tier });
      else if (!response || !response.ok) say('no_pack', { tier, url, status: response ? response.status : 'fetch failed' });
      else {
        try { pack = await response.json(); } catch (e) { say('pack_unreadable', { url, error: String(e && e.message || e) }); }
        marks.pack = now();
        const stamp = await stampOf(entries, tier).catch(() => '');   // no crypto.subtle outside a secure context: no pack
        if (pack && pack.format !== FORMAT[tier]) { say('pack_refused', { why: 'format', pack: pack.format, tier }); pack = null; }
        else if (pack && pack.stamp !== stamp) { say('pack_refused', { why: 'another build', pack: pack.stamp, stage: stamp }); pack = null; }
      }
    } else if (mode === 'capture' && tier !== 'both') {
      marks.stamp = await stampOf(await listing, tier).catch(() => '');
    }
    const dev = await createDevice(tier);
    if (!dev) return null;
    if (mode === 'capture') captureOn(dev);
    if (pack) {
      lookupOn(dev);
      const visit = visitOf(pack);
      say('replay', { tier, modules: (pack.modules || []).length, pipelines: (pack.pipelines || []).length, in_flight: pack.in_flight || 16,
        return_visit: visit.seen, replay: visit.replay });
      replay(pack, dev, visit).catch((e) => say('replay_failed', { error: String(e && e.message || e) }));   // not awaited: the engine may take the device first
      window.addEventListener('ue-ready', () => {
        marks.ready = now();
        say('ready', summary('ready'));
        try { localStorage.setItem(visitKey(pack), String(Date.now())); } catch (e) { /* a private window: every visit replays it all */ }
        // 10 s after ready the maps go: later creations go to the browser unchanged
        setTimeout(() => drop('ready + 10 s'), 10000);
      }, { once: true });
    }
    return dev;
  }
  function start(startArgs) {
    if (creating) return;
    creating = begin(startArgs).then((d) => {
      device = d;
      if (d && released) { d.destroy(); device = null; }
      return device;
    }, (e) => { say('device_failed', { error: String(e && e.message || e) }); return null; });
  }

  // ---- hand-off (wasm-loader.js, before the engine starts): the device when it is ready within ms, else null (the engine
  // requests its own, and a device that arrives later is released) ----
  function handOff(ms) {
    if (!creating) return Promise.resolve(null);
    const timeout = new Promise((resolve) => setTimeout(() => resolve(null), ms));
    return Promise.race([creating, timeout]).then((d) => {
      if (d) {
        handed = true;
        marks.handoff = now();
        say('handoff', { t: marks.handoff, modules: progress.modules, pipelines: progress.pipelines, pipelines_ready: progress.pipelines_ready });
        return d;
      }
      released = true;
      drop('no hand-off');
      if (device) { device.destroy(); device = null; }
      say('handoff_skipped', { why: 'not ready in ' + ms + ' ms' });
      return null;
    });
  }

  // The RHI's answer: a device it did not take is released
  window.addEventListener('ue-webgpu-device', (event) => {
    const detail = (event && event.detail) || {};
    marks.engine = now();
    marks.engine_page = !!detail.page;
    say('engine_device', { page: !!detail.page, why: detail.why || '', t: marks.engine });
    if (detail.page) { taken = true; kickTaken(); }
    else if (handed && device) { released = true; drop('engine device'); device.destroy(); device = null; }
  });

  window.uePrewarm = { mode, start, device: handOff, marks, summary: () => summary('asked') };
  say('armed', { mode });
})();
