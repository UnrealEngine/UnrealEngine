"use strict";
// Derived values with one owner and one rule: a value hangs off the record it derives from (WeakMap, never a
// property on the record) under a key, together with the identities it was computed from; it is recomputed when
// any of those identities changes. Array identity is the contract everywhere in this viewer (the store never
// re-wraps a typed array), so an identity list is a complete validity key.
const slots = new WeakMap();   // record -> Map<key, {deps, value}>

function same(a, b) { if(a.length !== b.length) return false; for(let i = 0; i < a.length; i++) if(a[i] !== b[i]) return false; return true; }

export function derive(rec, key, deps, compute) {
  let m = slots.get(rec);
  if(!m) { m = new Map(); slots.set(rec, m); }
  const hit = m.get(key);
  if(hit && same(hit.deps, deps)) return hit.value;
  const value = compute();
  m.set(key, {deps, value});
  return value;
}

// The cached value without computing it (a readout that only reports what a draw already built)
export function peek(rec, key) { const m = slots.get(rec); const hit = m && m.get(key); return hit ? hit.value : undefined; }

// A single-slot memo for a function whose inputs are identities rather than one record
export function memo1() {
  let last = null;
  return (deps, compute) => { if(last && same(last.deps, deps)) return last.value; last = {deps, value: compute()}; return last.value; };
}
