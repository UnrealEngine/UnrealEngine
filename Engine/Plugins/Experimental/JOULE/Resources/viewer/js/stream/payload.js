"use strict";
// One lifecycle for every binary payload a record owns: idle -> loading -> ready | unavailable. The state lives
// beside the record (WeakMap), never on it, and a fetch is single-flight: the draw path's non-awaiting request and
// a candidate's awaiting ensure share the same promise. The host supplies the transport and the landing callback,
// so this module knows neither the DOM nor the repaint.
import {PAYLOADS} from "./schema.js";

export const PAYLOAD = {IDLE: 0, LOADING: 1, READY: 2, UNAVAILABLE: 3};

const states = new WeakMap(), promises = new WeakMap(), errors = new WeakMap();
let fetchBin = null, onLanded = null, loading = 0;

export function configure(host) { fetchBin = host.fetchBin; onLanded = host.onLanded || null; }

export function state(rec) { return rec ? (states.get(rec) || PAYLOAD.IDLE) : PAYLOAD.IDLE; }
export function isReady(rec) { return state(rec) === PAYLOAD.READY; }
export function error(rec) { return errors.get(rec) || null; }
export function pending() { return loading; }

// Kick the fetch if needed; true when the record's arrays are usable right now
export function request(rec, kind) {
  if(!rec) return false;
  const s = state(rec);
  if(s === PAYLOAD.READY) return true;
  if(s === PAYLOAD.IDLE) start(rec, kind);
  return false;
}

// Awaitable form for callers that paint only once the bytes are in (a candidate's own frames)
export function ensure(rec, kind) {
  if(!rec || state(rec) === PAYLOAD.READY || state(rec) === PAYLOAD.UNAVAILABLE) return Promise.resolve();
  if(state(rec) === PAYLOAD.IDLE) start(rec, kind);
  return promises.get(rec) || Promise.resolve();
}

function start(rec, kind) {
  if(rec.bin == null || rec.bin < 0) { states.set(rec, PAYLOAD.UNAVAILABLE); errors.set(rec, "no payload"); return; }   // the emitter skipped it
  states.set(rec, PAYLOAD.LOADING); loading++;
  const p = fetchBin(rec.bin)
    .then(buf => { PAYLOADS[kind].apply(rec, buf); states.set(rec, PAYLOAD.READY); })
    .catch(err => {
      states.set(rec, PAYLOAD.UNAVAILABLE); errors.set(rec, String(err && err.message || err));
      console.error(kind + " payload", rec.bin, err);
    })
    .finally(() => { loading--; promises.delete(rec); if(onLanded) onLanded(rec, kind); });
  promises.set(rec, p);
}
