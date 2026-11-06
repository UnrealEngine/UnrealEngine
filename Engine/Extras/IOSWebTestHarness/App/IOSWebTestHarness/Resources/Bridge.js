// IOSWebTestHarness bridge. Injected at document start in every frame (NativeApp.md, "The bridge").
// Forwards console output, errors and harness.post() messages to the app in batches, and implements the
// page-side half of page.listFiles/readFile/pullFile and the synthetic input.* commands.
(function () {
  'use strict';
  if (window.__harnessBridge) return;
  const handlers = window.webkit && window.webkit.messageHandlers;
  const handler = handlers && handlers.harness;
  if (!handler) return;

  // Capture everything we use, so a page replacing globals cannot break the bridge.
  const postMessage = handler.postMessage.bind(handler);
  const perfNow = performance.now.bind(performance);
  const dateNow = Date.now.bind(Date);  // captured: a page replacing Date.now cannot skew input deadlines
  // Identifies this document: the app uses it to ignore late messages from a page being navigated away from.
  const timeOrigin = performance.timeOrigin || (Date.now() - perfNow());
  const setTimeoutF = window.setTimeout.bind(window);
  const clearTimeoutF = window.clearTimeout.bind(window);
  const rafF = window.requestAnimationFrame ? window.requestAnimationFrame.bind(window) : null;
  const jsonStringify = JSON.stringify;
  const jsonParse = JSON.parse;
  const StringF = String;
  const ArrayIsArray = Array.isArray;
  const isView = ArrayBuffer.isView;

  const VERSION = 1;
  const MAX_TEXT = 16384;
  const MAX_QUEUE = 2000;
  const CHUNK = 1024 * 1024;

  let seq = 0;
  let queue = [];
  let dropped = 0;
  let scheduled = false;

  function truncate(s) {
    return s.length > MAX_TEXT ? s.slice(0, MAX_TEXT) + '…[truncated ' + (s.length - MAX_TEXT) + ' chars]' : s;
  }

  function describeNode(n) {
    let s = n.nodeName ? n.nodeName.toLowerCase() : 'node';
    if (n.id) s += '#' + n.id;
    if (n.classList && n.classList.length) s += '.' + Array.from(n.classList).join('.');
    return '<' + s + '>';
  }

  function fmt(v) {
    try {
      if (typeof v === 'string') return v;
      if (v === undefined) return 'undefined';
      if (v === null) return 'null';
      const t = typeof v;
      if (t === 'number' || t === 'boolean' || t === 'bigint' || t === 'symbol') return StringF(v);
      if (t === 'function') return 'function ' + (v.name || '(anonymous)');
      if (v instanceof Error) return (v.name || 'Error') + ': ' + v.message;
      if (typeof Node !== 'undefined' && v instanceof Node) return describeNode(v);
      if (isView(v)) return (v.constructor && v.constructor.name || 'TypedArray') + '(' + (v.length !== undefined ? v.length : v.byteLength) + ')';
      if (v instanceof ArrayBuffer) return 'ArrayBuffer(' + v.byteLength + ')';
      // Only objects on the current path are cycles; the same object reached twice by different paths is not.
      // `this` is the object holding key k, so unwinding the stack to it leaves exactly x's ancestors.
      const path = [];
      const s = jsonStringify(v, function (k, x) {
        if (typeof x === 'bigint') return x.toString();
        if (typeof x === 'function') return '[Function]';
        if (x && typeof x === 'object') {
          while (path.length && path[path.length - 1] !== this) path.pop();
          if (path.indexOf(x) >= 0) return '[Circular]';
          path.push(x);
          if (isView(x)) return (x.constructor && x.constructor.name || 'TypedArray') + '(' + x.length + ')';
          if (typeof Node !== 'undefined' && x instanceof Node) return describeNode(x);
        }
        return x;
      });
      if (s !== undefined) return s;
      return StringF(v);
    } catch (e) {
      try { return StringF(v); } catch (e2) { return '[unprintable]'; }
    }
  }

  // console.log('%s is %d', 'x', 5) style substitution, then the remaining arguments space-separated.
  function format(args) {
    if (!args.length) return '';
    let parts = [];
    let rest = args;
    if (typeof args[0] === 'string' && args[0].indexOf('%') >= 0 && args.length > 1) {
      let i = 1;
      const head = args[0].replace(/%([sdifoOc%])/g, function (m, c) {
        if (c === '%') return '%';
        if (i >= args.length) return m;
        const a = args[i++];
        switch (c) {
          case 's': return typeof a === 'string' ? a : fmt(a);
          case 'd': case 'i': return StringF(parseInt(a, 10));
          case 'f': return StringF(parseFloat(a));
          case 'c': return '';
          default: return fmt(a);
        }
      });
      parts.push(head);
      rest = Array.prototype.slice.call(args, i);
    } else {
      parts.push(fmt(args[0]));
      rest = Array.prototype.slice.call(args, 1);
    }
    for (let j = 0; j < rest.length; j++) parts.push(fmt(rest[j]));
    return truncate(parts.join(' '));
  }

  function flush() {
    scheduled = false;
    if (dropped > 0) {
      queue.push({ kind: 'dropped', count: dropped, seq: ++seq, t: perfNow() });
      dropped = 0;
    }
    if (!queue.length) return;
    const batch = queue;
    queue = [];
    queueBytes = 0;
    try {
      const p = postMessage({ type: 'batch', origin: timeOrigin, entries: batch });
      if (p && p.catch) p.catch(function () {});
    } catch (e) {
      // Not structured-cloneable; send it again as plain strings.
      try {
        postMessage({ type: 'batch', origin: timeOrigin, entries: batch.map(function (e) { return jsonParse(jsonStringify(e)); }) });
      } catch (e2) {}
    }
  }

  function schedule() {
    if (scheduled) return;
    scheduled = true;
    let done = false;
    let timer = 0;
    const fire = function () {
      if (done) return;
      done = true;
      clearTimeoutF(timer);
      flush();
    };
    timer = setTimeoutF(fire, 50);
    if (rafF) { try { rafF(fire); } catch (e) {} }
  }

  // The queue is bounded by entries and by (approximate) size, so a page logging large values cannot pile up memory.
  const MAX_QUEUE_BYTES = 4 * 1024 * 1024;
  let queueBytes = 0;
  function sizeOf(entry) {
    let n = 64;
    for (const k in entry) {
      const v = entry[k];
      n += typeof v === 'string' ? v.length : (v && typeof v === 'object' ? 1024 : 8);
    }
    if (entry.payload !== undefined) { try { n += jsonStringify(entry.payload).length; } catch (e) {} }
    return n;
  }
  function enqueue(entry) {
    const size = sizeOf(entry);
    if (queue.length >= MAX_QUEUE || queueBytes + size > MAX_QUEUE_BYTES) {
      dropped++;
      schedule();
      return;
    }
    entry.seq = ++seq;
    entry.t = perfNow();
    queue.push(entry);
    queueBytes += size;
    schedule();
  }

  // ---- console ----
  const levels = ['log', 'info', 'warn', 'error', 'debug'];
  const con = window.console;
  for (const level of levels) {
    const original = con[level];
    if (typeof original !== 'function') continue;
    const wrapped = function () {
      try {
        const entry = { kind: 'console', level: level, text: format(arguments) };
        if (level === 'error') {
          let stack = null;
          for (let i = 0; i < arguments.length; i++) {
            if (arguments[i] instanceof Error && arguments[i].stack) { stack = StringF(arguments[i].stack); break; }
          }
          if (!stack) {
            try { stack = (new Error().stack || '').split('\n').slice(1).join('\n'); } catch (e) {}
          }
          if (stack) entry.stack = truncate(stack);
        }
        enqueue(entry);
      } catch (e) {}
      return original.apply(this, arguments);
    };
    try { con[level] = wrapped; } catch (e) {}
  }

  window.addEventListener('error', function (e) {
    try {
      enqueue({
        kind: 'error',
        message: truncate(StringF(e.message || (e.error && e.error.message) || 'error')),
        source: e.filename || '',
        line: e.lineno || 0,
        column: e.colno || 0,
        stack: e.error && e.error.stack ? truncate(StringF(e.error.stack)) : null,
      });
    } catch (x) {}
  });

  window.addEventListener('unhandledrejection', function (e) {
    try {
      const r = e.reason;
      enqueue({
        kind: 'rejection',
        reason: truncate(r instanceof Error ? (r.name || 'Error') + ': ' + r.message : fmt(r)),
        stack: r && r.stack ? truncate(StringF(r.stack)) : null,
      });
    } catch (x) {}
  });

  // Do not lose the last entries when the page goes away.
  window.addEventListener('pagehide', flush);
  document.addEventListener('visibilitychange', function () { if (document.visibilityState === 'hidden') flush(); });

  // ---- memory ----
  // Safari has no performance.memory, but the bridge runs before the page: it notes every WebAssembly.Memory the page
  // creates or a module exports, so webview.memory can report the wasm heaps (most of an Unreal page's memory).
  const wasmMemories = [];  // WeakRefs where available, so tracking never keeps a memory alive
  const WA = window.WebAssembly;
  const WAMemory = WA && WA.Memory;
  function trackMemory(m) {
    try {
      if (!(m instanceof WAMemory)) return;
      for (const r of wasmMemories) { if ((r.deref ? r.deref() : r) === m) return; }
      wasmMemories.push(typeof WeakRef === 'function' ? new WeakRef(m) : m);
    } catch (e) {}
  }
  function trackInstance(inst) {
    try {
      const ex = inst && inst.exports;
      if (ex) for (const k of Object.keys(ex)) trackMemory(ex[k]);
    } catch (e) {}
  }
  if (WAMemory) {
    try {
      const Memory = function Memory(desc) {
        const m = new WAMemory(desc);
        trackMemory(m);
        return m;
      };
      Memory.prototype = WAMemory.prototype;  // instanceof WebAssembly.Memory still holds
      Object.setPrototypeOf(Memory, WAMemory);
      WA.Memory = Memory;
      const wrap = function (name, pick) {
        const orig = WA[name];
        if (typeof orig !== 'function') return;
        WA[name] = function () {
          const r = orig.apply(this, arguments);
          if (r && typeof r.then === 'function') r.then(function (v) { trackInstance(pick(v)); }, function () {});
          else trackInstance(pick(r));
          return r;
        };
      };
      wrap('instantiate', function (v) { return v && v.instance ? v.instance : v; });
      wrap('instantiateStreaming', function (v) { return v && v.instance; });
      const Instance = WA.Instance;
      if (typeof Instance === 'function') {
        const I = function Instance(mod, imports) {
          const inst = new Instance(mod, imports);
          trackInstance(inst);
          if (imports) for (const ns of Object.keys(imports)) {
            const o = imports[ns];
            if (o) for (const k of Object.keys(o)) trackMemory(o[k]);
          }
          return inst;
        };
        I.prototype = Instance.prototype;
        Object.setPrototypeOf(I, Instance);
        WA.Instance = I;
      }
    } catch (e) {}
  }
  function memoryInfo() {
    let bytes = 0, largest = 0, count = 0, shared = 0;
    for (let i = wasmMemories.length - 1; i >= 0; i--) {
      const m = wasmMemories[i].deref ? wasmMemories[i].deref() : wasmMemories[i];
      if (!m) { wasmMemories.splice(i, 1); continue; }
      let n = 0;
      try { n = m.buffer.byteLength; } catch (e) {}
      count++; bytes += n; if (n > largest) largest = n;
      try { if (typeof SharedArrayBuffer !== 'undefined' && m.buffer instanceof SharedArrayBuffer) shared++; } catch (e) {}
    }
    return { ok: true, wasm: { count: count, bytes: bytes, largest: largest, shared: shared } };
  }

  // ---- harness.post ----
  const MAX_MESSAGE = 256 * 1024;
  function post(obj) {
    let payload;
    try {
      const s = jsonStringify(obj);
      // The app keeps events in memory and on disk: large payloads are replaced by a note of their size.
      payload = s === undefined ? null : (s.length > MAX_MESSAGE ? { truncated: true, size: s.length } : jsonParse(s));
    } catch (e) {
      payload = truncate(fmt(obj));
    }
    enqueue({ kind: 'message', payload: payload });
  }

  try {
    Object.defineProperty(window, 'harness', {
      value: Object.freeze({ post: post, version: VERSION }),
      writable: true, configurable: true, enumerable: false,
    });
  } catch (e) {}

  // ---- files ----
  function fail(code, message) { return { ok: false, code: code, message: StringF(message) }; }

  function splitPath(p) { return StringF(p || '').split('/').filter(function (x) { return x && x !== '.'; }); }

  async function toBlob(x) {
    if (x instanceof Blob) return x;
    if (x instanceof ArrayBuffer) return new Blob([x]);
    if (isView(x)) return new Blob([new Uint8Array(x.buffer, x.byteOffset, x.byteLength)]);
    if (typeof x === 'string') return new Blob([x]);
    if (ArrayIsArray(x)) return new Blob([new Uint8Array(x)]);
    throw new Error('provider.read returned an unsupported type');
  }

  function blobToBase64(blob) {
    return new Promise(function (resolve, reject) {
      if (blob.size === 0) { resolve(''); return; }
      const r = new FileReader();
      r.onload = function () {
        const s = StringF(r.result);
        const i = s.indexOf(',');
        resolve(i >= 0 ? s.slice(i + 1) : '');
      };
      r.onerror = function () { reject(r.error || new Error('FileReader failed')); };
      r.readAsDataURL(blob);
    });
  }

  async function opfsDir(parts) {
    if (!navigator.storage || !navigator.storage.getDirectory) throw Object.assign(new Error('OPFS not available'), { code: 'unsupported' });
    let dir = await navigator.storage.getDirectory();
    for (const p of parts) dir = await dir.getDirectoryHandle(p);
    return dir;
  }

  async function opfsFile(path) {
    const parts = splitPath(path);
    if (!parts.length) throw Object.assign(new Error('not a file'), { code: 'not_found' });
    const dir = await opfsDir(parts.slice(0, -1));
    const fh = await dir.getFileHandle(parts[parts.length - 1]);
    return await fh.getFile();
  }

  const providers = {
    provider: {
      available: function () { return !!(window.__harnessFiles && typeof window.__harnessFiles.read === 'function'); },
      list: async function (path) {
        const p = window.__harnessFiles;
        if (typeof p.list !== 'function') throw Object.assign(new Error('provider has no list()'), { code: 'unsupported' });
        const entries = await p.list(path);
        return (entries || []).map(function (e) {
          return { name: StringF(e.name), size: Number(e.size || 0), isDir: !!e.isDir };
        });
      },
      open: async function (path) { return await toBlob(await window.__harnessFiles.read(path)); },
    },
    opfs: {
      available: function () { return !!(navigator.storage && navigator.storage.getDirectory); },
      list: async function (path) {
        const dir = await opfsDir(splitPath(path));
        const out = [];
        for await (const [name, h] of dir.entries()) {
          if (h.kind === 'file') {
            let size = 0;
            try { size = (await h.getFile()).size; } catch (e) {}
            out.push({ name: name, size: size, isDir: false });
          } else {
            out.push({ name: name, size: 0, isDir: true });
          }
        }
        out.sort(function (a, b) { return a.name < b.name ? -1 : a.name > b.name ? 1 : 0; });
        return out;
      },
      open: opfsFile,
    },
    fetch: {
      available: function () { return typeof fetch === 'function'; },
      list: async function () { throw Object.assign(new Error('fetch cannot list directories'), { code: 'unsupported' }); },
      // For page.pullFile: the response body as a stream, so it is sent as it arrives instead of buffered whole.
      stream: async function (path, deadline) {
        const url = StringF(path).replace(/^\/+/, '/');
        // Aborted at the command's deadline, so a stalled server does not leave the fetch pending for ever.
        const ctl = typeof AbortController !== 'undefined' ? new AbortController() : null;
        if (ctl && deadline) setTimeoutF(function () { ctl.abort(); }, Math.max(0, deadline - dateNow()));
        let r;
        try {
          r = await fetch(url, { cache: 'default', signal: ctl ? ctl.signal : undefined });
        } catch (e) {
          throw Object.assign(new Error('fetch ' + url + ' failed: ' + (e && e.message ? e.message : StringF(e))), { code: 'internal' });
        }
        if (!r.ok) throw Object.assign(new Error('HTTP ' + r.status + ' for ' + url), { code: r.status === 404 ? 'not_found' : 'internal' });
        if (!r.body || !r.body.getReader) return { blob: await r.blob() };
        return { reader: r.body.getReader() };
      },
      open: async function (path, maxBytes) {
        const url = StringF(path).replace(/^\/+/, '/');
        const ctl = typeof AbortController !== 'undefined' ? new AbortController() : null;
        let r;
        try {
          r = await fetch(url, { cache: 'default', signal: ctl ? ctl.signal : undefined });
        } catch (e) {
          // Network, CORS or similar: not a missing file.
          throw Object.assign(new Error('fetch ' + url + ' failed: ' + (e && e.message ? e.message : StringF(e))), { code: 'internal' });
        }
        if (!r.ok) throw Object.assign(new Error('HTTP ' + r.status + ' for ' + url), { code: r.status === 404 ? 'not_found' : 'internal' });
        // Refuse before downloading the body when the size is known to be over the limit.
        // Content-Length is the encoded size when the body is compressed; only trust it for identity responses.
        // Only for same-origin responses: a CORS response hides Content-Encoding, so its length may be the encoded one.
        const encoded = r.type !== 'basic' || (r.headers.get('Content-Encoding') || 'identity').toLowerCase() !== 'identity';
        const len = encoded ? NaN : Number(r.headers.get('Content-Length'));
        if (maxBytes !== undefined && maxBytes !== null && len > maxBytes) {
          if (ctl) ctl.abort();
          throw Object.assign(new Error('file is ' + len + ' bytes; maxBytes is ' + maxBytes + ' (use page.pullFile)'), { code: 'too_large' });
        }
        if (maxBytes === undefined || maxBytes === null || !r.body || !r.body.getReader) return await r.blob();
        // No (or an understated) Content-Length: read with a running limit instead of buffering everything.
        const reader = r.body.getReader();
        const parts = [];
        let total = 0;
        for (;;) {
          const { done, value } = await reader.read();
          if (done) break;
          total += value.byteLength;
          if (total > maxBytes) {
            try { reader.cancel(); } catch (e) {}
            throw Object.assign(new Error('file is over maxBytes (' + maxBytes + '); use page.pullFile'), { code: 'too_large' });
          }
          parts.push(value);
        }
        return new Blob(parts);
      },
    },
  };

  function sourcesFor(source) {
    source = source || 'auto';
    if (source === 'auto') return ['provider', 'opfs', 'fetch'];
    if (!Object.prototype.hasOwnProperty.call(providers, source)) throw Object.assign(new Error('unknown source ' + source), { code: 'bad_request' });
    return [source];
  }

  // Tries each source in order; returns { source, value } or throws the most relevant error.
  async function trySources(source, fn) {
    const errors = [];
    let specific = null;  // a failure other than "not found" (bad_request, internal...) is the more useful answer
    let list;
    try { list = sourcesFor(source); } catch (e) { return fail('bad_request', e.message); }
    for (const s of list) {
      const p = providers[s];
      if (!p.available()) { errors.push(s + ': not available'); continue; }
      try {
        return { ok: true, source: s, value: await fn(p, s) };
      } catch (e) {
        if (e && e.code === 'too_large') return fail('too_large', e.message);
        let msg = e && e.message ? e.message : StringF(e);
        if (s === 'opfs' && e && e.name === 'UnknownError') msg += ' (OPFS needs a persistent web view: webview.create persistent: true)';
        errors.push(s + ': ' + msg);
        // Our own errors carry a string code; DOMExceptions have a numeric legacy `code`, so map those by name.
        const c = e && e.name === 'NotFoundError' ? 'not_found'
          : (e && typeof e.code === 'string' ? e.code : (e && e.name ? 'internal' : null));
        if (c && c !== 'not_found' && !specific) specific = c;
      }
    }
    return fail(specific || 'not_found', errors.join('; ') || 'no source available');
  }

  async function listFiles(path, source) {
    const r = await trySources(source, function (p) { return p.list(path || '/'); });
    if (!r.ok) return r;
    return { ok: true, source: r.source, entries: r.value };
  }

  async function readFile(path, source, maxBytes) {
    const r = await trySources(source, function (p) { return p.open(path, maxBytes); });
    if (!r.ok) return r;
    const blob = r.value;
    if (maxBytes !== undefined && maxBytes !== null && blob.size > maxBytes) return fail('too_large', 'file is ' + blob.size + ' bytes; maxBytes is ' + maxBytes + ' (use page.pullFile)');
    return { ok: true, source: r.source, size: blob.size, base64: await blobToBase64(blob) };
  }

  async function sendChunk(xfer, offset, blob, total, last) {
    const b64 = await blobToBase64(blob);
    await postMessage({ type: 'file.chunk', xfer: xfer, offset: offset, base64: b64, total: total, last: last });
  }

  // A streamed body: chunks are sent as data arrives; the total is unknown (-1) until the last chunk.
  async function pullStream(xfer, reader, source) {
    let parts = [], buffered = 0, offset = 0;
    try {
      for (;;) {
        const { done, value } = await reader.read();
        if (!done) { parts.push(value); buffered += value.byteLength; }
        if (done || buffered >= CHUNK) {
          // At most CHUNK per message (one read can be larger); a remainder under CHUNK waits for more data.
          let blob = new Blob(parts);
          parts = []; buffered = 0;
          while (blob.size > CHUNK || (!done && blob.size === CHUNK)) {
            const piece = blob.slice(0, CHUNK);
            blob = blob.slice(CHUNK);
            await sendChunk(xfer, offset, piece, -1, false);
            offset += piece.size;
          }
          if (done) {
            await sendChunk(xfer, offset, blob, offset + blob.size, true);  // the last (maybe empty) piece
            offset += blob.size;
          } else if (blob.size > 0) {
            parts = [blob]; buffered = blob.size;
          }
        }
        if (done) break;
      }
    } catch (e) {
      try { reader.cancel(); } catch (x) {}
      return fail('internal', 'transfer cancelled: ' + (e && e.message ? e.message : StringF(e)));
    }
    return { ok: true, source: source, size: offset };
  }

  async function pullFile(xfer, path, source, deadline) {
    const r = await trySources(source, function (p, s) { return s === 'fetch' ? p.stream(path, deadline) : p.open(path); });
    if (!r.ok) return r;
    if (r.value && r.value.reader) return await pullStream(xfer, r.value.reader, r.source);
    const blob = r.value && r.value.blob ? r.value.blob : r.value;
    const total = blob.size;
    let offset = 0;
    do {
      const end = Math.min(total, offset + CHUNK);
      const b64 = await blobToBase64(blob.slice(offset, end));
      try {
        await postMessage({ type: 'file.chunk', xfer: xfer, offset: offset, base64: b64, total: total, last: end >= total });
      } catch (e) {
        return fail('internal', 'transfer cancelled: ' + (e && e.message ? e.message : StringF(e)));
      }
      offset = end;
    } while (offset < total);
    return { ok: true, source: r.source, size: total };
  }

  // ---- input ----
  const sleep = function (ms) { return new Promise(function (r) { setTimeoutF(r, Math.max(0, ms || 0)); }); };
  const POINTER_ID = 1;

  function describeTarget(el) {
    if (!el) return 'none';
    let s = el.tagName ? el.tagName.toLowerCase() : StringF(el.nodeName || 'node').toLowerCase();
    if (el.id) s += '#' + el.id;
    if (el.classList && el.classList.length) s += '.' + Array.from(el.classList).join('.');
    return s;
  }

  function targetAt(x, y) { return hit(x, y).el; }

  // The element under page point (x, y), looking inside same-origin iframes. dx/dy convert page coordinates to that
  // element's viewport (subtract them).
  // Also returns the page-to-frame transform (local = (page - o) / s), so other points (a swipe's end) map the same
  // way even when they fall outside that frame.
  function hit(x, y) {
    let doc = document, el = null, lx = x, ly = y;
    let ox = 0, oy = 0, sx = 1, sy = 1;
    for (let depth = 0; depth < 8; depth++) {
      el = doc.elementFromPoint(lx, ly);
      if (!el || (el.tagName !== 'IFRAME' && el.tagName !== 'FRAME')) break;
      let inner = null;
      try { inner = el.contentDocument; } catch (e) {}
      if (!inner) break;  // cross-origin: the iframe element itself is the target
      const r = el.getBoundingClientRect();
      // The frame may be scaled (CSS transforms): borders and content scale together. layout size =
      // clientWidth + 2 * clientLeft (approximately; scrollbars aside), on-screen size = r.width.
      const fx = (el.clientWidth + el.clientLeft * 2) ? r.width / (el.clientWidth + el.clientLeft * 2) : 1;
      const fy = (el.clientHeight + el.clientTop * 2) ? r.height / (el.clientHeight + el.clientTop * 2) : 1;
      const cx = r.left + el.clientLeft * fx, cy = r.top + el.clientTop * fy;  // content box origin, this level
      lx = (lx - cx) / (fx || 1);
      ly = (ly - cy) / (fy || 1);
      ox += cx * sx; oy += cy * sy;   // compose with the outer levels
      sx *= fx || 1; sy *= fy || 1;
      doc = inner;
    }
    return { el: el || document.body || document.documentElement, lx: lx, ly: ly, ox: ox, oy: oy, sx: sx, sy: sy };
  }

  function viewOf(el) { return (el && el.ownerDocument && el.ownerDocument.defaultView) || window; }

  function pointer(type, el, x, y) {
    try {
      const up = type === 'pointerup' || type === 'pointercancel';
      const ev = new PointerEvent(type, {
        bubbles: true, cancelable: true, composed: true, view: viewOf(el),
        clientX: x, clientY: y, screenX: x, screenY: y,
        pointerId: POINTER_ID, pointerType: 'touch', isPrimary: true,
        width: 1, height: 1, pressure: up ? 0 : 0.5,
        button: type === 'pointermove' ? -1 : 0, buttons: up ? 0 : 1,
      });
      return el.dispatchEvent(ev);
    } catch (e) { return true; }
  }

  function touch(type, el, x, y) {
    try {
      if (typeof Touch === 'undefined' || typeof TouchEvent === 'undefined') return true;
      const t = new Touch({
        identifier: POINTER_ID, target: el, clientX: x, clientY: y, screenX: x, screenY: y,
        pageX: x + viewOf(el).scrollX, pageY: y + viewOf(el).scrollY, radiusX: 1, radiusY: 1, force: type === 'touchend' ? 0 : 0.5,
      });
      const active = type === 'touchend' || type === 'touchcancel' ? [] : [t];
      const ev = new TouchEvent(type, {
        bubbles: true, cancelable: true, composed: true, view: viewOf(el),
        touches: active, targetTouches: active, changedTouches: [t],
      });
      return el.dispatchEvent(ev);
    } catch (e) { return true; }
  }

  function mouse(type, el, x, y) {
    try {
      return el.dispatchEvent(new MouseEvent(type, {
        bubbles: true, cancelable: true, composed: true, view: viewOf(el), detail: 1,
        clientX: x, clientY: y, screenX: x, screenY: y, button: 0, buttons: type === 'mousedown' ? 1 : 0,
      }));
    } catch (e) { return true; }
  }

  function focusable(el) {
    const f = el && el.closest && el.closest('input, textarea, select, button, a[href], [contenteditable], [tabindex]');
    return f || null;
  }

  function inViewport(x, y) {
    return x >= 0 && y >= 0 && x < window.innerWidth && y < window.innerHeight;
  }

  async function tap(px, py, holdMs) {
    if (!inViewport(px, py)) return fail('bad_request', 'point (' + px + ', ' + py + ') is outside the viewport (' + window.innerWidth + 'x' + window.innerHeight + ')');
    const h = hit(px, py);
    const el = h.el, x = h.lx, y = h.ly;
    const p1 = pointer('pointerdown', el, x, y);
    const t1 = touch('touchstart', el, x, y);
    await sleep(holdMs === undefined ? 50 : holdMs);
    if (expired()) {
      // Timed out during the hold: cancel the touch rather than complete it (no release, no click).
      pointer('pointercancel', el, x, y);
      touch('touchcancel', el, x, y);
      return fail('timeout', 'tap cancelled at its deadline');
    }
    pointer('pointerup', el, x, y);
    const t2 = touch('touchend', el, x, y);
    // Like a browser: cancelling a touch event suppresses the compatibility mouse events and the click; cancelling
    // pointerdown suppresses only the compatibility mouse events. Nothing more once the deadline has passed.
    if (expired()) return fail('timeout', 'tap released, but no click: its command timed out');
    if (t1 && t2) {
      let down = true;
      if (p1 !== false) {
        mouse('mousemove', el, x, y);
        down = mouse('mousedown', el, x, y);
      }
      // A cancelled mousedown keeps focus where it is (toolbars do this to keep an editor focused).
      const f = focusable(el);
      if (down && f && typeof f.focus === 'function') { try { f.focus(); } catch (e) {} }
      if (p1 !== false) mouse('mouseup', el, x, y);
      if (expired()) return fail('timeout', 'tap released, but no click: its command timed out');
      mouse('click', el, x, y);
    }
    return { ok: true, target: describeTarget(el) };
  }

  async function swipe(pfX, pfY, ptX, ptY, durationMs, steps) {
    if (!inViewport(pfX, pfY)) return fail('bad_request', 'start point is outside the viewport');
    steps = Math.max(1, steps || 20);
    durationMs = durationMs === undefined ? 300 : durationMs;
    const h = hit(pfX, pfY);
    const el = h.el;
    // Both points in the start's frame, through the same transform (the end may lie outside that frame).
    const fromX = h.lx, fromY = h.ly;
    const toX = (ptX - h.ox) / h.sx, toY = (ptY - h.oy) / h.sy;
    pointer('pointerdown', el, fromX, fromY);
    touch('touchstart', el, fromX, fromY);
    let x = fromX, y = fromY;
    for (let i = 1; i <= steps; i++) {
      await sleep(durationMs / steps);
      if (expired()) {
        // Timed out mid-swipe: cancel where the pointer is, so the page does not see a completed drag.
        pointer('pointercancel', el, x, y);
        touch('touchcancel', el, x, y);
        return fail('timeout', 'swipe cancelled at its deadline');
      }
      x = fromX + (toX - fromX) * i / steps;
      y = fromY + (toY - fromY) * i / steps;
      pointer('pointermove', el, x, y);
      touch('touchmove', el, x, y);
    }
    if (expired()) {  // a slow final move handler can take it past the deadline: cancel, not complete
      pointer('pointercancel', el, x, y);
      touch('touchcancel', el, x, y);
      return fail('timeout', 'swipe cancelled at its deadline');
    }
    pointer('pointerup', el, toX, toY);
    touch('touchend', el, toX, toY);
    return { ok: true, target: describeTarget(el) };
  }


  const KEYCODES = {
    Backspace: 8, Tab: 9, Enter: 13, Shift: 16, Control: 17, Alt: 18, Pause: 19, CapsLock: 20, Escape: 27, ' ': 32,
    PageUp: 33, PageDown: 34, End: 35, Home: 36, ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40,
    Insert: 45, Delete: 46, Meta: 91, ';': 186, '=': 187, ',': 188, '-': 189, '.': 190, '/': 191, '`': 192,
    '[': 219, '\\': 220, ']': 221, "'": 222,
  };
  const CODES = {
    ' ': 'Space', Enter: 'Enter', Escape: 'Escape', Tab: 'Tab', Backspace: 'Backspace', Delete: 'Delete',
    ArrowLeft: 'ArrowLeft', ArrowUp: 'ArrowUp', ArrowRight: 'ArrowRight', ArrowDown: 'ArrowDown',
    Shift: 'ShiftLeft', Control: 'ControlLeft', Alt: 'AltLeft', Meta: 'MetaLeft', ';': 'Semicolon', '=': 'Equal',
    ',': 'Comma', '-': 'Minus', '.': 'Period', '/': 'Slash', '`': 'Backquote', '[': 'BracketLeft', '\\': 'Backslash',
    ']': 'BracketRight', "'": 'Quote', Home: 'Home', End: 'End', PageUp: 'PageUp', PageDown: 'PageDown', Insert: 'Insert',
  };

  function keyInfo(key, code) {
    let kc = KEYCODES[key] || 0;
    let c = code || CODES[key] || '';
    if (key.length === 1) {
      const up = key.toUpperCase();
      if (up >= 'A' && up <= 'Z') { kc = up.charCodeAt(0); c = c || 'Key' + up; }
      else if (key >= '0' && key <= '9') { kc = key.charCodeAt(0); c = c || 'Digit' + key; }
    } else {
      const m = /^F(\d{1,2})$/.exec(key);
      if (m) { kc = 111 + Number(m[1]); c = c || key; }
    }
    return { keyCode: kc, code: c || key };
  }

  // The focused element, following focus into same-origin iframes.
  function keyTarget() {
    let doc = document;
    for (let depth = 0; depth < 8; depth++) {
      const a = doc.activeElement;
      if (a && (a.tagName === 'IFRAME' || a.tagName === 'FRAME')) {
        let inner = null;
        try { inner = a.contentDocument; } catch (e) {}
        if (inner) { doc = inner; continue; }
      }
      if (a && a !== doc.body) return a;
      return doc.body || doc.documentElement;
    }
    return doc.body || doc.documentElement;
  }

  // Modifier keys currently held down by input.key (down without up), reflected in later key events.
  const held = { Shift: false, Control: false, Alt: false, Meta: false };

  function keyEvent(type, key, code, el) {
    const info = keyInfo(key, code);
    if (key in held) held[key] = type !== 'keyup';
    const ev = new KeyboardEvent(type, {
      key: key, code: info.code, bubbles: true, cancelable: true, composed: true, view: viewOf(el),
      shiftKey: held.Shift, ctrlKey: held.Control, altKey: held.Alt, metaKey: held.Meta,
    });
    const kc = type === 'keypress' ? (key.length === 1 ? key.charCodeAt(0) : info.keyCode) : info.keyCode;
    try {
      Object.defineProperty(ev, 'keyCode', { get: function () { return kc; } });
      Object.defineProperty(ev, 'which', { get: function () { return kc; } });
      if (type === 'keypress') Object.defineProperty(ev, 'charCode', { get: function () { return kc; } });
    } catch (e) {}
    return el.dispatchEvent(ev);
  }

  async function key(k, code, down, up, holdMs) {
    const el = keyTarget();
    if (down !== false) keyEvent('keydown', k, code, el);
    if (down !== false && up !== false) await sleep(holdMs === undefined ? 30 : holdMs);
    if (expired()) {
      // Timed out during the hold: release the key (like a tap's pointercancel) so it is not left pressed.
      if (up !== false) keyEvent('keyup', k, code, el);
      return fail('timeout', 'key released early: its command timed out');
    }
    if (up !== false) keyEvent('keyup', k, code, el);
    return { ok: true, target: describeTarget(el) };
  }

  // `typed` (a Map per input.text call) serves controls without a text selection (number, email...): their value
  // is rebuilt from what it was before typing plus everything typed, because a control such as a number input
  // sanitises intermediate strings ("-" on the way to "-1") to "".
  // Input types that take typed text (checkboxes, ranges, colours, files... do not).
  const TEXT_TYPES = { text: 1, search: 1, url: 1, tel: 1, email: 1, password: 1, number: 1, '': 1 };

  // Sets a control's value through the prototype's setter, as user typing does, so frameworks that track the value
  // (React) see the following input event as a change.
  function setValue(el, v) {
    const proto = el.tagName === 'TEXTAREA' ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
    const d = Object.getOwnPropertyDescriptor(proto, 'value');
    if (d && d.set) d.set.call(el, v); else el.value = v;
  }

  function insertText(el, ch, typed) {
    if (el && el.tagName === 'INPUT' && !TEXT_TYPES[(el.getAttribute('type') || '').toLowerCase()]) return;
    if (el && (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA')) {
      if (el.readOnly || el.disabled) return;  // typing does not change these
      if (ch === '\n' && el.tagName !== 'TEXTAREA') return;  // Enter does not insert into a single-line input
      let s = null, e = null;
      try { s = el.selectionStart; e = el.selectionEnd; } catch (x) {}
      const hasSelection = typeof s === 'number' && typeof el.setRangeText === 'function';
      const state = hasSelection ? null : (typed.get(el) || { base: StringF(el.value), text: '' });
      // maxlength limits what a user can type (scripts are not limited, so enforce it here).
      if (el.maxLength >= 0) {
        const length = hasSelection ? el.value.length - (e - s) : state.base.length + state.text.length;
        if (length + ch.length > el.maxLength) return;  // ch.length: 2 for characters outside the BMP (emoji)
      }
      const before = new InputEvent('beforeinput', {
        bubbles: true, cancelable: true, composed: true,
        inputType: ch === '\n' ? 'insertLineBreak' : 'insertText', data: ch === '\n' ? null : ch,
      });
      if (!el.dispatchEvent(before)) return;  // the page refused this edit
      if (hasSelection) {
        el.setRangeText(ch, s, e, 'end');
      } else {
        state.text += ch;
        typed.set(el, state);
        setValue(el, state.base + state.text);
      }
      el.dispatchEvent(new InputEvent('input', {
        bubbles: true, composed: true,
        inputType: ch === '\n' ? 'insertLineBreak' : 'insertText', data: ch === '\n' ? null : ch,
      }));
    } else if (el && el.isContentEditable) {
      try {
        const doc = el.ownerDocument || document;  // the editor's own document (it may be in an iframe)
        if (ch === '\n') doc.execCommand('insertLineBreak', false);
        else doc.execCommand('insertText', false, ch);
      } catch (x) {}
    }
  }

  async function text(t) {
    const typed = new Map();
    let el = keyTarget();
    for (const ch of StringF(t)) {
      if (expired()) return fail('timeout', 'typing stopped at its deadline');
      // The focused element is looked up per character: pages move focus while typing (one-time-code boxes).
      el = keyTarget();
      const k = ch === '\n' ? 'Enter' : ch;
      // A cancelled keydown or keypress stops the character being typed, as in a browser.
      const okDown = keyEvent('keydown', k, undefined, el);
      if (okDown) {
        const okPress = keyEvent('keypress', k, undefined, el);
        if (expired()) return fail('timeout', 'typing stopped at its deadline');  // handlers may have taken a while
        if (okPress) insertText(el, ch, typed);
      }
      keyEvent('keyup', k, undefined, el);
      await sleep(0);
    }
    return { ok: true, target: describeTarget(el) };
  }

  // Input operations run one at a time: a tap from one client must not land in the middle of another's swipe
  // (they share the pointer id).
  let inputChain = Promise.resolve();
  // Each input call's first argument is its command's deadline (ms since 1970). A call still queued at its deadline
  // never runs; swipes and typing stop there. The native command has already reported a timeout by then.
  let currentDeadline = 0;
  function expired() { return currentDeadline > 0 && dateNow() > currentDeadline; }

  function serialized(fn) {
    return function (deadline) {
      const args = Array.prototype.slice.call(arguments, 1);
      const run = inputChain.then(function () {
        if (deadline && dateNow() > deadline) return fail('timeout', 'timed out before it started (queued behind other input)');
        currentDeadline = deadline || 0;
        return Promise.resolve(fn.apply(null, args)).finally(function () { currentDeadline = 0; });
      });
      inputChain = run.catch(function () {});
      return run;
    };
  }

  function wrap(fn) {
    return async function () {
      try { return await fn.apply(null, arguments); }
      catch (e) { return fail(e && e.code || 'internal', e && e.message ? e.message : StringF(e)); }
    };
  }

  Object.defineProperty(window, '__harnessBridge', {
    value: Object.freeze({
      version: VERSION,
      flush: flush,
      memory: wrap(memoryInfo),
      listFiles: wrap(listFiles),
      readFile: wrap(readFile),
      pullFile: wrap(pullFile),
      input: Object.freeze({ tap: wrap(serialized(tap)), swipe: wrap(serialized(swipe)), key: wrap(serialized(key)),
        text: wrap(serialized(text)) }),
    }),
    writable: false, configurable: false, enumerable: false,
  });
})();
