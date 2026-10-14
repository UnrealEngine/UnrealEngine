"use strict";
// Lanes: one per top-level job (a partition chart, or the lone main solve). The lane a scope belongs to: climb to
// the top-level scope; under a partition root the lane is the chart scope directly below it (the root itself is the
// pipeline lane), else the top scope is the lane. Pure functions over the store; the cursor (focus, playheads) is
// the session's.

export function newLane(scope, label, chart, ts) { return {scope, label, chart, ts: ts != null ? ts : 0, tsEnd: null, frames: [], pipeline: false}; }

function topPath(store, sid) {
  const path = []; let s = sid, guard = 0;
  while(s != null && store.scopes[s] && guard++ < 64) {
    path.push(s); const p = store.scopes[s].parent;
    if(p == null || p < 0 || !store.scopes[p]) break;
    s = p;
  }
  return path;   // [sid, parent, ..., top]
}

export function laneIndexOf(store, sid) {
  if(sid == null) sid = store.curScope;
  const cached = store.laneOf[sid]; if(cached != null) return cached;
  const path = topPath(store, sid); if(!path.length) return 0;
  const top = path[path.length - 1], topSc = store.scopes[top];
  let root = top;
  if(topSc && topSc.partition) {
    if(path.length < 2) { store.laneOf[sid] = pipelineLane(store); return store.laneOf[sid]; }
    root = path[path.length - 2];
  }
  let idx = store.lanes.findIndex(l => l.scope === root);
  if(idx < 0) {
    const sc = store.scopes[root] || {};
    store.lanes.push(newLane(root, sc.label || ("scope " + root), sc.chart != null ? sc.chart : -1, sc.ts));
    sortLanes(store);
    idx = store.lanes.findIndex(l => l.scope === root);
  }
  store.laneOf[sid] = idx; return idx;
}

function pipelineLane(store) {
  let idx = store.lanes.findIndex(l => l.pipeline);
  if(idx < 0) { idx = 0; store.lanes[0].pipeline = true; }
  return idx;
}

// Chart lanes in chart order, the pipeline lane (if any) last; focus follows the lane's scope, so a re-sort cannot move it
function sortLanes(store) {
  store.lanes.sort((a, b) => (a.pipeline ? 1 : 0) - (b.pipeline ? 1 : 0) || (a.chart - b.chart) || (a.ts - b.ts));
  reindexLanes(store);
}

export function reindexLanes(store) { store.laneOf = {}; store.lanes.forEach((l, i) => { store.laneOf[l.scope] = i; }); }

export function jobLanes(store) { return store.lanes.filter(l => !l.pipeline); }

// Tagged events name their scope; untagged ones take the replay origin's, else the stream-order scope
export function laneOfEvent(store, e, origin) {
  const sid = e.scope != null ? e.scope : (origin && origin.scope != null ? origin.scope : store.curScope);
  return store.lanes[laneIndexOf(store, sid)];
}
