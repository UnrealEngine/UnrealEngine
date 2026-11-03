// w174 (Docs/Plans/browser-lanes.md D2): the capability check. Lane D2. A classic script: its top-level names are shared
// with the page's other scripts, which index.html loads in order (wasm-harness, wasm-compat, wasm-play, wasm-loader).
//
// The build is wasm64 with threads and SIMD (WasmToolChain.cs: -m64 -pthread -msimd128, a 1 GB heap growing to 4 GB) and
// draws with WebGPU; textures are cooked to the desktop BC formats only (WasmTargetPlatformControls.h), so an adapter
// without texture-compression-bc cannot show them. check() runs the synchronous tests before the loader fetches anything;
// probe() asks for the GPU adapter and reports its name, features and limits; report() gathers both for the bench and
// ?compat=1 pages. Safari has no Memory64, so it cannot run this build (browser-port.md D3).

window.ueCompat = (() => {
  // Tiny modules for WebAssembly.validate: shared 64-bit memory (memory flags 0x07: max, shared, i64) and one v128 function
  const memory64Threads = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 4, 1, 7, 1, 1]);
  const memory64 = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 3, 1, 4, 1]);
  const simd = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 5, 1, 96, 0, 1, 123, 3, 2, 1, 0, 10, 22, 1, 20, 0, 253, 12,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 11]);
  const validates = (bytes) => { try { return WebAssembly.validate(bytes); } catch (e) { return false; } };

  // The browser, for messages and the report. Chromium's brands when it has them, else the user agent
  function browser() {
    const ua = navigator.userAgent;
    const brands = (navigator.userAgentData && navigator.userAgentData.brands) || [];
    const brand = (name) => brands.find(b => b.brand === name);
    const match = (re) => { const m = ua.match(re); return m ? m[1] : ''; };
    let name = 'unknown';
    let version = '';
    if (brand('Microsoft Edge')) { name = 'Edge'; version = brand('Microsoft Edge').version; }
    else if (brand('Google Chrome')) { name = 'Chrome'; version = brand('Google Chrome').version; }
    else if (/Firefox\//.test(ua)) { name = 'Firefox'; version = match(/Firefox\/(\d+)/); }
    else if (/Edg\//.test(ua)) { name = 'Edge'; version = match(/Edg\/(\d+)/); }
    else if (/Chrome\//.test(ua)) { name = brand('Chromium') ? 'Chromium' : 'Chrome'; version = match(/Chrome\/(\d+)/); }
    else if (/Safari\//.test(ua)) { name = 'Safari'; version = match(/Version\/(\d+)/); }
    const os = /Windows/.test(ua) ? 'Windows' : /Android/.test(ua) ? 'Android' : /iPhone|iPad/.test(ua) ? 'iOS'
      : /Mac OS X/.test(ua) ? 'macOS' : /CrOS/.test(ua) ? 'ChromeOS' : /Linux/.test(ua) ? 'Linux' : 'unknown';
    const mobile = (navigator.userAgentData && navigator.userAgentData.mobile) || /Android|iPhone|iPad|Mobile/.test(ua)
      || (os === 'macOS' && navigator.maxTouchPoints > 1);
    return { name, version: Number(version) || version, os, mobile, ua };
  }

  // Linux and the Steam Deck (Daniel, 2026-10-29, QA-0006 option A: "Message plus native Deck build"): the flags that give stock
  // Chrome a WebGPU adapter there, and the native build, which runs on Linux and the Deck through Proton without them. A page
  // that hosts a download names it with <meta name="ue-native-build" content="<url>">
  const nativeBuild = document.querySelector('meta[name=ue-native-build]')?.content || '';
  // UE59 POL-3: the compatibility policy is the project's (index.html <meta>; POL-48 fills them from project settings):
  // ue-min-cpus and ue-min-memory-gb (below them: a warning), ue-texture-formats (WebGPU features the cooked textures need;
  // missing: the game cannot start), ue-mobile (warn | block | allow), ue-browser-advice (the line non-Chrome browsers read;
  // "none" for no line)
  const setting = (name, fallback) => { const v = document.querySelector('meta[name=' + name + ']')?.content; return v === undefined || v === '' ? fallback : v; };
  const policy = {
    minCpus: Number(setting('ue-min-cpus', '4')) || 0,
    minMemoryGb: Number(setting('ue-min-memory-gb', '8')) || 0,
    textureFormats: setting('ue-texture-formats', 'texture-compression-bc').split(',').map((s) => s.trim()).filter(Boolean),
    mobile: setting('ue-mobile', 'warn'),
    browserAdvice: setting('ue-browser-advice', ''),
  };
  const linuxAdvice = 'Chrome on Linux keeps WebGPU off. To play here, open chrome://flags, set "Vulkan" (#enable-vulkan) to '
    + 'Enabled and "Choose ANGLE graphics backend" (#use-angle) to Vulkan, restart the browser and reload this page (on a Steam Deck, '
    + 'in Desktop Mode). On Linux and the Steam Deck the native Windows build runs better, through Proton (the Steam compatibility '
    + 'layer)' + (nativeBuild ? ': ' + nativeBuild : '') + '.';

  // Each test: id, pass, and the line a player reads when it fails
  function tests() {
    const b = browser();
    const isolated = !!window.crossOriginIsolated && typeof SharedArrayBuffer !== 'undefined';
    const browserHint = b.name === 'Safari' || b.os === 'iOS'
      ? 'Safari cannot run this build yet: it has no 64-bit WebAssembly memory (Memory64). Try it in Chrome on a desktop.'
      : b.name === 'Firefox'
        ? 'Try it in Chrome.'
        : (b.name === 'Chrome' ? 'Update Chrome to the current version.' : 'Try it in Chrome.');
    return [
      { id: 'secure_context', pass: !!window.isSecureContext,
        message: 'Open the game over https or from localhost: browsers turn off WebGPU and shared memory on plain http pages.' },
      { id: 'webassembly', pass: typeof WebAssembly === 'object', message: 'This browser has no WebAssembly. ' + browserHint },
      { id: 'memory64', pass: validates(memory64), message: 'This browser has no 64-bit WebAssembly memory (Memory64). ' + browserHint },
      { id: 'threads', pass: validates(memory64Threads), message: 'This browser cannot share 64-bit WebAssembly memory between threads. ' + browserHint },
      { id: 'simd', pass: validates(simd), message: 'This browser has no WebAssembly SIMD. ' + browserHint },
      { id: 'cross_origin_isolated', pass: isolated,
        message: 'The page is not cross-origin isolated, so the game cannot start its threads. The server must send the '
          + 'Cross-Origin-Opener-Policy: same-origin and Cross-Origin-Embedder-Policy: require-corp headers (see _headers).' },
      { id: 'webgpu', pass: !!navigator.gpu,
        message: b.name === 'Firefox'
          ? 'WebGPU is off in this Firefox. Firefox has it on Windows from version 141; elsewhere, try it in Chrome.'
          : b.os === 'Linux'
            ? 'WebGPU is off in this browser. ' + linuxAdvice
            : 'This browser has no WebGPU. ' + browserHint },
      { id: 'mobile', pass: !(policy.mobile === 'block' && b.mobile),
        message: 'This game needs a desktop or laptop computer: phones and tablets are not supported.' },
    ];
  }

  // null when the synchronous tests pass, else the first failure's message (secure context first: it explains the others)
  function check() {
    const failed = tests().find(t => !t.pass);
    return failed ? failed.message : null;
  }

  // Chrome on Windows compiles WGSL through D3D12 with DXC, or with FXC when DXC is unavailable, and pipelines then compile about
  // 6x slower (w172: the sky 87 s against 4.6-6.8 s). The page cannot ask which; Chrome offers subgroups and shader-f16 on D3D12
  // only with DXC, so their presence says DXC and their absence says FXC, most likely
  function shaderCompiler(adapter) {
    if (browser().os !== 'Windows' || !/Chrome|Chromium|Edge/.test(browser().name)) return 'n/a';
    return adapter.features.has('subgroups') || adapter.features.has('shader-f16') ? 'dxc' : 'fxc (likely)';
  }

  // An integrated GPU, from the adapter's vendor and architecture: true, false, or null when the browser says nothing (Firefox)
  // or the name does not tell (an AMD APU reports the same rdna-N as a discrete card; the GPU timing check of the resolution
  // calibration decides those). Chrome on Windows runs WebGPU on the compositor's GPU and ignores powerPreference, so a
  // hybrid laptop often lands on the integrated one
  function integrated(info) {
    const vendor = (info.vendor || '').toLowerCase();
    const architecture = (info.architecture || '').toLowerCase();
    if (!vendor && !architecture) return null;
    if (vendor === 'intel') return !/hpg|alchemist|battlemage/.test(architecture);
    if (vendor === 'nvidia') return false;
    return null;
  }

  // The adapter, as the RHI asks for it (WebGPUDevice.cpp: high performance). Resolves to { message, adapter }; message is
  // null when the game can draw. Cached: the loader and the report share one request
  let probed = null;
  function probe() {
    if (probed) return probed;
    probed = (async () => {
      if (!navigator.gpu) return { message: 'This browser has no WebGPU.', adapter: null };
      let adapter = null;
      try {
        adapter = await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' });
      } catch (e) {
        return { message: 'The browser refused a WebGPU adapter: ' + e, adapter: null };
      }
      if (!adapter) {
        const page = browser().name === 'Firefox' ? 'about:support' : browser().name === 'Edge' ? 'edge://gpu' : 'chrome://gpu';
        // Stock Chrome on Linux gives no adapter, NVIDIA included (EMA w174-stock, Chrome 156 on an L4): Vulkan alone, ANGLE on
        // Vulkan alone and --enable-unsafe-webgpu with Vulkan all fail; Vulkan with ANGLE on Vulkan plays S2. Project runs pass
        // those switches, so only a stock browser shows this. Tested as switches on NVIDIA, not through the flags page or on AMD
        if (browser().os === 'Linux' && /Chrome|Chromium|Edge/.test(browser().name)) {
          return { message: linuxAdvice, adapter: null };
        }
        return { message: `WebGPU has no GPU to use here: the GPU or its driver may be blocked by the browser (see ${page}).`, adapter: null };
      }
      let info = adapter.info || {};
      if (!adapter.info && adapter.requestAdapterInfo) {
        try { info = await adapter.requestAdapterInfo(); } catch (e) { info = {}; }
      }
      const limits = {};
      for (const key in adapter.limits) limits[key] = adapter.limits[key];
      const summary = {
        vendor: info.vendor || '', architecture: info.architecture || '', device: info.device || '',
        description: info.description || '', fallback: !!(adapter.isFallbackAdapter || info.isFallbackAdapter),
        features: [...adapter.features].sort(), limits,
        shader_compiler: shaderCompiler(adapter),
        integrated: integrated(info),
      };
      let message = null;
      const missingFormats = policy.textureFormats.filter((f) => !adapter.features.has(f));
      if (missingFormats.length) {
        message = missingFormats.includes('texture-compression-bc')
          ? 'This GPU has no BC texture compression in WebGPU, which the game\'s textures use. Use a desktop or laptop '
            + 'with an NVIDIA, AMD, Intel or Apple silicon GPU.'
          : 'This GPU lacks WebGPU features the game\'s textures need (' + missingFormats.join(', ') + ').';
      }
      // ?bench=: the bench page prepares its script before the game starts (wasm-bench.js)
      if (!message && window.ueBench) message = await window.ueBench.wait;
      return { message, adapter: summary };
    })();
    return probed;
  }

  // Warnings that do not stop the game
  function warnings(adapter) {
    const b = browser();
    const list = [];
    if (b.mobile && policy.mobile === 'warn') list.push('Phones and tablets are not supported: the game needs a keyboard and mouse or a gamepad, and more memory than most phones give a page.');
    if (navigator.deviceMemory && policy.minMemoryGb && navigator.deviceMemory < policy.minMemoryGb) list.push(`This device reports ${navigator.deviceMemory} GB of memory; the game is made for ${policy.minMemoryGb} GB or more, so it may run out.`);
    if (policy.minCpus && (navigator.hardwareConcurrency || 0) < policy.minCpus) list.push(`This device reports ${navigator.hardwareConcurrency || '?'} logical CPUs; the game is made for ${policy.minCpus} or more, so it may not keep up.`);
    if (adapter && adapter.shader_compiler === 'fxc (likely)') list.push('The browser compiles shaders with FXC here (no DXC), so the first start compiles about 6x slower.');
    if (adapter && adapter.integrated && browser().os === 'Windows') {
      list.push('The game is running on the integrated GPU. If this computer also has an NVIDIA or AMD graphics card, open '
        + 'Windows Settings > System > Display > Graphics, add ' + browser().name + ', set it to High performance, and restart the browser.');
    }
    if (adapter && adapter.fallback) list.push('WebGPU is running on a software renderer (no GPU), so the game will be very slow.');
    return list;
  }

  // The GPU timing check (w174): a fixed fragment load (a full-screen pass, 48 iterations of noise and fused multiply-adds per
  // pixel) drawn into a 1920x1080 target, timed with timestamp queries when the adapter offers them (Chrome rounds them to
  // 0.1 ms without its unsafe flag: the measured span is several ms) and else by the wall time to onSubmittedWorkDone. It runs
  // on a device of its own while the game downloads, and is destroyed before the game asks for its device. ms is the median
  // per draw; mpix_per_ms the throughput. The resolution pick maps ms to a screen percentage (pickScreenPercentage)
  const benchShader = `
    @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
      let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
      return vec4f(p * 2.0 - 1.0, 0.0, 1.0);
    }
    @fragment fn fs(@builtin(position) c: vec4f) -> @location(0) vec4f {
      var v = vec3f(c.xy * 0.001, 0.5);
      for (var k = 0; k < 48; k++) {
        v = fract(sin(v.yzx * 12.9898 + v.zxy * 78.233) * 43758.5453) * 0.5 + v * 0.5;
        v = fma(v, vec3f(1.0001), vec3f(0.0001));
      }
      return vec4f(v, 1.0);
    }`;
  let benched = null;
  function gpuBench() {
    if (benched) return benched;
    benched = (async () => {
      try {
        const adapter = await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' });
        if (!adapter) return null;
        const timed = adapter.features.has('timestamp-query');
        const device = await adapter.requestDevice({ requiredFeatures: timed ? ['timestamp-query'] : [] });
        const width = 1920, height = 1080, draws = 6, rounds = 5;
        const target = device.createTexture({ size: [width, height], format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT });
        const module = device.createShaderModule({ code: benchShader });
        const pipeline = await device.createRenderPipelineAsync({ layout: 'auto', vertex: { module, entryPoint: 'vs' },
          fragment: { module, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] }, primitive: { topology: 'triangle-list' } });
        const querySet = timed ? device.createQuerySet({ type: 'timestamp', count: 2 }) : null;
        const resolve = timed ? device.createBuffer({ size: 16, usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC }) : null;
        const read = timed ? device.createBuffer({ size: 16, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST }) : null;
        const samples = [];
        // No long warm-up: on EMA the L4 and L40S were at boost during the check (2,040 and 2,520 MHz) and a 400 ms warm-up only
        // pushed the L4 into its power limit, about 10 % slower (w174-gb); round 0 below warms the pipeline
        const warmStart = performance.now();
        for (let round = 0; round < rounds + 1; round++) {
          const encoder = device.createCommandEncoder();
          const pass = encoder.beginRenderPass({ colorAttachments: [{ view: target.createView(), loadOp: 'clear', storeOp: 'store' }],
            ...(timed ? { timestampWrites: { querySet, beginningOfPassWriteIndex: 0, endOfPassWriteIndex: 1 } } : {}) });
          pass.setPipeline(pipeline);
          for (let d = 0; d < draws; d++) pass.draw(3);
          pass.end();
          if (timed) { encoder.resolveQuerySet(querySet, 0, 2, resolve, 0); encoder.copyBufferToBuffer(resolve, 0, read, 0, 16); }
          const t0 = performance.now();
          device.queue.submit([encoder.finish()]);
          await device.queue.onSubmittedWorkDone();
          const wall = performance.now() - t0;
          let ms = wall;
          if (timed) {
            await read.mapAsync(GPUMapMode.READ);
            const t = new BigUint64Array(read.getMappedRange());
            const span = Number(t[1] - t[0]) / 1e6;
            read.unmap();
            if (span > 0) ms = span;
          }
          if (round > 0) samples.push(ms / draws); // round 0 is the first with timestamps
        }
        device.destroy();
        samples.sort((x, y) => x - y);
        const ms = samples[Math.floor(samples.length / 2)];
        return { ms: +ms.toFixed(3), total_ms: Math.round(performance.now() - warmStart), mpix_per_ms: +(width * height / 1e6 / ms).toFixed(2), timer: timed ? 'timestamp' : 'wall',
          samples: samples.map(x => +x.toFixed(3)) };
      } catch (e) {
        return { error: String(e) };
      }
    })();
    return benched;
  }

  // The starting screen percentage from the GPU timing check. Calibration (Docs/Validation/web-qa-w174/resolution.md): on the
  // TR's RTX 5080 the S2 collapse costs 1.48 ms of GPU at 72.9 % of 1920x1080 (Chrome, WEBGPU_GPU, every submission timed) and the
  // check reads 0.164 ms, so the scene costs about 9x the check's ms at 72.9 %, scaling with pixels. The pick is the largest
  // step whose predicted collapse cost stays within 6 ms, about a third of a 60 Hz frame (the rest is headroom for spikes, TAA
  // history and the CPU-bound frame overlapping). 8 ms first: the L4's 0.350 ms on lanes-16 then picked 115 (w161), above what
  // the 5080's numbers support for a card a third of its speed; 6 ms gives the L4 100 until an S2 A/B at 100 and 115 on the L4
  // decides. EMA: L4 0.35-0.39 ms (100 %), L40S 0.11 ms (133 %). The check runs at boost clocks, the game often at idle ones
  // (w168), so this picks a resolution, not a frame time; dynamic resolution corrects it while playing
  const sceneFactor = 9.0, budgetMs = 6, baseSp = 72.9;
  const resolutionSteps = [72.9, 85, 100, 115, 133];
  function pickScreenPercentage(bench) {
    if (!bench || !(bench.ms > 0)) return null;
    const sp = baseSp * Math.sqrt(budgetMs / (sceneFactor * bench.ms));
    let pick = resolutionSteps[0];
    for (const step of resolutionSteps) if (step <= sp) pick = step;
    return pick;
  }

  // w183 (Daniel, 2026-10-30: "Incorporate being able to switch to the high end on the desktop tier and pick it automatically based
  // on the GPU class you find"): the renderer and preset from the adapter's features and the same GPU check. The desktop tier
  // (SP_WEBGPU_SM5, w177: deferred lighting, Lumen GI, distance fields, TSR) needs subgroups, clip-distances and
  // texture-formats-tier2, and a stage cooked for it: wasm-tiers.json at the stage root lists
  // "shaderPlatforms": ["ES3_1", "SM5"] (or "sm5": true); a stage without the file is mobile only, so this is a no-op there. One
  // -WebGPUSM5 cook serves both tiers (w177). The RHI checks its limits again and stays on ES3_1 if they fall short. Medium is the
  // only validated desktop level (w177, 2026-10-30: GI High still issues ~20 indirect dispatches a frame). Slower GPUs than the
  // threshold below stay on the mobile renderer, whose first start is Low. Firefox has no subgroups, so it stays mobile.
  // ?tier=desktop|mobile and a game menu's choice (localStorage ue.<project>.renderer, written by the game) override the pick
  // web-lanes f5fe3029d (w177, 2026-10-31): shader-f16 is not needed. The WGSL shader format compiles every shader without 16-bit
  // types (ShaderFormatWGSL.cpp bEnable16bitTypes = false) and the RHI never requests it; EMA's Linux Chrome L4 and L40S offer no
  // shader-f16 and ran the SM5 tier with 0 WebGPU errors
  const desktopFeatures = ['subgroups', 'clip-distances', 'texture-formats-tier2'];
  // the check's ms per draw (w177): L40S 0.109 (cloud, 3 runs), L4 0.327-0.329 (cloud) and 0.354-0.403 (Windows Chrome). Desktop
  // Medium at 0.42 or less, just above the L4's slowest reading; slower GPUs stay mobile. No High bucket: only Medium is validated
  const desktopTiers = [{ ms: 0.42, preset: 'Medium' }];
  // w183 (a fast desktop GPU defaulted to low graphics settings): the mobile
  // renderer's first start by GPU class too. A GPU whose check reads 0.2 ms per draw or less (RTX 5080 0.164, L40S 0.110) starts
  // at High (lanes39's ES3_1 shadow check: the 5080 held 16.7 ms through the S2 collapse at every preset); slower ones keep Low.
  // A game applies it on the first start of a tier only, so a menu choice stands (POL-7 adds the engine's consumer)
  const mobileTiers = [{ ms: 0.2, preset: 'High' }];
  let stageTiers = null;
  function tiers() {
    if (!stageTiers) {
      stageTiers = fetch('wasm-tiers.json', { cache: 'no-cache' }).then(r => (r.ok ? r.json() : {})).catch(() => ({}));
    }
    return stageTiers;
  }
  // Storage keys of this project's page (two projects on one host keep their own choices)
  const storageKey = (name) => 'ue.' + ((document.querySelector('meta[name=ue-project]') || {}).content || 'game') + '.' + name;
  function pickTier(adapter, ms, stage) {
    const missing = adapter ? desktopFeatures.filter(f => !adapter.features.includes(f)) : desktopFeatures;
    let choice = query.get('tier') || '';
    if (!choice) { try { choice = localStorage.getItem(storageKey('renderer')) || ''; } catch (e) { choice = ''; } }
    const mobileStep = ms > 0 ? mobileTiers.find(t => ms <= t.ms) : null;
    const mobile = (why) => ({ tier: 'mobile', preset: mobileStep ? mobileStep.preset : null, why });
    const sm5 = stage && (stage.sm5 === true || (Array.isArray(stage.shaderPlatforms) && stage.shaderPlatforms.includes('SM5')));
    if (!sm5) return mobile('this build has the mobile renderer only');
    if (choice === 'mobile') return mobile('chosen in the menu');
    if (missing.length) return mobile('the GPU has no ' + missing.join(', '));
    if (choice === 'desktop') return { tier: 'desktop', preset: (desktopTiers.find(t => ms <= t.ms) || desktopTiers[desktopTiers.length - 1]).preset, why: 'chosen in the menu' };
    if (!(ms > 0)) return mobile('no GPU timing');
    const step = desktopTiers.find(t => ms <= t.ms);
    return step ? { tier: 'desktop', preset: step.preset, why: 'GPU class' } : mobile('a GPU below the desktop tier\'s class');
  }

  // The start arguments from the GPU check (the loader appends them before the game starts): -WebScreenPercentage=NN, applied
  // once, on the first start (POL-7: the engine's consumer), and the tier's -WebGPUSM5 and -WebQualityPreset=.
  // UE59 WEB-9: the check (a second WebGPU device, 0.5-3 s) runs only where its result is read: for the tier pick when the
  // stage has two tiers (wasm-tiers.json), and for the starting resolution only with <meta name="ue-gpucheck" content="1">
  // or ?gpucheck=1 (the 6 ms budget below was fitted to one game's scene). The check runs on a first visit only, started with the adapter probe so it overlaps the downloads;
  // the pick is kept in localStorage and passed again on later visits (the game ignores the resolution once its settings
  // exist, and applies the preset when the tier changes). Harness runs keep the default unless ?gpucheck=1; ?sp=NN forces a
  // value. pick() describes the result for the loading screen's step
  let started = null;
  let picked = { source: 'none' };
  // The mobile pick passes -WebGPUNoSM5: the engine starts the desktop tier by itself when the project targets it
  // (bTargetDesktopTier, WebGPUDevice.cpp), so without the switch a mobile pick on a two-tier stage still ran SM5 (
  // ?tier=mobile logged "-WebGPUSM5: the desktop tier runs")
  function tierArgs(t) {
    if (t.tier === 'desktop') return ['-WebGPUSM5', '-WebQualityPreset=' + t.preset];
    return ['-WebGPUNoSM5'].concat(t.preset ? ['-WebQualityPreset=' + t.preset] : []);
  }
  // Harness runs skip the GPU check but keep an explicit ?tier= (the play fixture's tier arms)
  function harnessTierArgs() {
    const choice = query.get('tier');
    if (choice === 'desktop') { picked = { ...picked, tier: 'desktop', why: '?tier=desktop' }; return ['-WebGPUSM5']; }
    if (choice === 'mobile') { picked = { ...picked, tier: 'mobile', why: '?tier=mobile' }; return ['-WebGPUNoSM5']; }
    return [];
  }
  function startArgs() {
    if (started) return started;
    started = (async () => {
      const forcedSp = Number(query.get('sp'));
      const forced = forcedSp >= 50 && forcedSp <= 200 ? forcedSp : null;
      const benchMode = !!query.get('bench');
      if (query.get('compat') === '1') return [];
      if (query.get('harness') === '1' && query.get('gpucheck') !== '1' && !benchMode) {
        if (forced) { picked = { source: 'forced', screen_percentage: forced }; return ['-WebScreenPercentage=' + forced].concat(harnessTierArgs()); }
        return harnessTierArgs();
      }
      // Review P9: ?sp=NN and ?bench= set the resolution only; the tier is still picked (a desktop machine keeps the desktop
      // renderer, and the bench measures the tier a player gets). The bench runs fresh each time (no stored value)
      const stage = await tiers();
      const sm5 = stage && (stage.sm5 === true || (Array.isArray(stage.shaderPlatforms) && stage.shaderPlatforms.includes('SM5')));
      const resolution = benchMode || query.get('gpucheck') === '1' || (document.querySelector('meta[name=ue-gpucheck]') || {}).content === '1';
      const spArgs = (sp) => (forced ? ['-WebScreenPercentage=' + forced] : resolution && sp ? ['-WebScreenPercentage=' + sp] : []);
      if (!sm5 && !resolution) {
        picked = forced ? { source: 'forced', screen_percentage: forced, tier: 'mobile' } : { source: 'none', tier: 'mobile' };
        return spArgs(null);
      }
      let stored = null;
      if (!benchMode) { try { stored = JSON.parse(localStorage.getItem(storageKey('gpucheck')) || 'null'); } catch (e) { stored = null; } }
      const gpu = await probe();
      if (stored && stored.ms) {
        const tier = pickTier(gpu.adapter, stored.ms, stage);
        picked = { source: forced ? 'forced' : 'stored', ms: stored.ms, screen_percentage: forced || (resolution ? stored.screen_percentage : null), ...tier };
        console.log('WEB_TIER ' + JSON.stringify(picked));
        return spArgs(stored.screen_percentage).concat(tierArgs(tier));
      }
      if (gpu.message) return spArgs(null);
      const bench = await gpuBench();
      const sp = pickScreenPercentage(bench);
      const tier = pickTier(gpu.adapter, bench && bench.ms, stage);
      picked = { source: forced ? 'forced' : 'measured', bench, ms: bench && bench.ms, screen_percentage: forced || (resolution ? sp : null), ...tier };
      console.log('WEB_GPU_CHECK ' + JSON.stringify({ bench, screen_percentage: sp, tier }));
      if (sp && !benchMode && !forced) {
        try { localStorage.setItem(storageKey('gpucheck'), JSON.stringify({ screen_percentage: sp, ms: bench.ms, at: Date.now() })); } catch (e) { /* private window */ }
      }
      return spArgs(sp).concat(tierArgs(tier));
    })();
    return started;
  }
  function pick() { return picked; }

  // Every browser but Chrome gets a line that says to try Chrome (no other browser is named); Firefox also hears why (it
  // compiles one WebGPU pipeline at a time). The game's name is the page title. POL-3 makes the text a project setting
  function advice() {
    const name = browser().name;
    if (name === 'Chrome' || policy.browserAdvice === 'none') return null;
    if (policy.browserAdvice) return policy.browserAdvice;
    const game = document.title && !document.title.includes('%') ? document.title : 'This game';
    return name === 'Firefox'
      ? game + ' plays much better in Chrome: try it there. Firefox compiles its shaders one at a time, so this first start takes longer.'
      : game + ' plays best in Chrome: try it there.';
  }

  // Everything, for the bench page and ?compat=1
  async function report() {
    const t = tests();
    const gpu = await probe();
    const b = browser();
    const pass = t.every(x => x.pass) && !gpu.message;
    // The GPU check only where asked for (?compat=1, the bench page, ?gpucheck=1): harness runs log report() at start-up, and a
    // second device's 0.5-3 s of load there would move their start-up timings
    const wanted = query.get('compat') === '1' || !!query.get('bench') || query.get('gpucheck') === '1';
    const bench = pass && wanted ? await gpuBench() : null;
    return {
      version: 1, pass,
      reason: t.find(x => !x.pass)?.message || gpu.message || null,
      browser: b,
      cpus: navigator.hardwareConcurrency || null,
      device_memory_gb: navigator.deviceMemory || null,
      screen: { width: screen.width, height: screen.height, dpr: window.devicePixelRatio || 1 },
      tests: Object.fromEntries(t.map(x => [x.id, x.pass])),
      adapter: gpu.adapter,
      gpu_bench: bench,
      screen_percentage: pickScreenPercentage(bench),
      warnings: warnings(gpu.adapter),
    };
  }

  return { check, probe, report, warnings, browser, gpuBench, pickScreenPercentage, startArgs, pick, pickTier, advice, policy };
})();

// ?bench=<kind>: a project that stages its own wasm-bench.js (the engine template has none) gets it loaded; the script sets
// window.ueBench.args (its UE arguments) and resolves window.ueBench.wait before the game starts
if (query.get('bench')) {
  window.ueBench = { kind: query.get('bench'), args: [] };
  window.ueBench.wait = new Promise((resolve) => { window.ueBench.resolve = resolve; });
  const element = document.createElement('script');
  element.src = 'wasm-bench.js';
  element.onerror = () => window.ueBench.resolve('This stage has no wasm-bench.js.');
  document.head.appendChild(element);
}

// ?compat=1: a report card in place of the game (it replaces the page; the loader stops at check()'s message)
if (query.get('compat') === '1') {
  window.ueCompatOnly = true;
  window.addEventListener('DOMContentLoaded', async () => {
    const r = await window.ueCompat.report();
    // Review P10: every interpolated value is escaped (the title, the reason and warnings carry project settings; the adapter
    // strings come from the browser)
    const h = (v) => String(v ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
    const rows = Object.entries(r.tests).map(([k, v]) => `<tr><td>${v ? 'pass' : 'FAIL'}</td><td>${h(k)}</td></tr>`).join('');
    const a = r.adapter;
    document.body.innerHTML = `<div class="card" style="margin:24px auto"><h1>Can this browser run ${h(document.title && !document.title.includes('%') ? document.title : 'this game')}?</h1>
      <p class="sub">${r.pass ? 'Yes.' : 'No: ' + h(r.reason)}</p>
      <p>${h(r.browser.name)} ${h(r.browser.version)} on ${h(r.browser.os)}; ${h(r.cpus)} logical CPUs${r.device_memory_gb ? ', ' + h(r.device_memory_gb) + ' GB' : ''}</p>
      <p>GPU: ${a ? h([a.vendor, a.architecture, a.device || a.description].filter(Boolean).join(' ') + (a.fallback ? ' (software)' : '') + (a.shader_compiler !== 'n/a' ? '; shader compiler ' + a.shader_compiler : '')) : 'none'}</p>
      ${r.gpu_bench && r.gpu_bench.ms ? `<p>GPU check: ${h(r.gpu_bench.ms)} ms per draw (${h(r.gpu_bench.mpix_per_ms)} Mpix/ms, ${h(r.gpu_bench.timer)}); starting resolution ${h(r.screen_percentage ?? 'the default')} %</p>` : ''}
      ${r.warnings.map(w => `<p style="color:var(--accent)">${h(w)}</p>`).join('')}
      <table>${rows}</table>
      <details><summary>Report (JSON)</summary><pre id="compat-json" style="white-space:pre-wrap;font-size:12px"></pre></details>
      <div class="row" style="margin-top:12px"><button id="compat-copy">Copy the report</button></div></div>`;
    document.body.style.overflow = 'auto';
    const json = JSON.stringify(r, null, 1);
    document.getElementById('compat-json').textContent = json;
    document.getElementById('compat-copy').onclick = () => navigator.clipboard.writeText(json);
    console.log('WEB_COMPAT ' + JSON.stringify(r));
  });
}

// Harness runs (?harness=1: run_page.py, EMA): the report once in the console, so every run records its browser and adapter
if (query.get('harness') === '1') window.ueCompat.report().then(r => console.log('WEB_COMPAT ' + JSON.stringify(r)));
