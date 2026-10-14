"use strict";
// The transport: the SSE stream with its resume and loss detection, and the two fetches. The browser's
// EventSource reconnects on its own with Last-Event-ID (the server answers with retry: 250 and id: lines), so
// resume costs nothing here; "lost" is what we call a connection that stayed down for LOST_AFTER_MS.
import {KINDS, ROUTES} from "./schema.js";

const LOST_AFTER_MS = 3000;   // a few retry: 250 rounds; shorter flags every reconnect hiccup as a crash

export const stream = {status: "connecting"};   // connecting | live | lost

let es = null, lostTimer = 0;

export function connect(host) {
  es = new EventSource(ROUTES.events);
  const alive = () => {
    if(lostTimer) { clearTimeout(lostTimer); lostTimer = 0; }
    if(stream.status !== "live") { stream.status = "live"; host.onStatus(); }
  };
  es.onopen = alive;
  es.onmessage = ev => {
    alive();
    let e = null;
    try { e = JSON.parse(ev.data); } catch(err) { console.error(err, ev.data); }
    if(e) {
      try { host.onEvent(e); } catch(err) { console.error("event failed", e.t, err); }
      if(e.t === KINDS.done) closeStream();   // the capture is complete: no reconnects after this
    }
    host.onMessage();
  };
  es.onerror = () => {
    if(lostTimer || !es) return;
    lostTimer = setTimeout(() => {
      lostTimer = 0;
      if(es && es.readyState !== EventSource.OPEN) { stream.status = "lost"; host.onStatus(); }
    }, LOST_AFTER_MS);
  };
  return es;
}

function closeStream() {
  try { if(es) es.close(); } catch(_) {}
  es = null;
  if(lostTimer) { clearTimeout(lostTimer); lostTimer = 0; }
}

export function fetchBin(id) {
  return fetch(ROUTES.bin(id)).then(r => { if(!r.ok) throw new Error("bin " + r.status); return r.arrayBuffer(); });
}

export function fetchBlob(key) {
  return fetch(ROUTES.cand(key)).then(r => r.json());
}
