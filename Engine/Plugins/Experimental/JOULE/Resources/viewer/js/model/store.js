"use strict";
// The streamed solve state: plain data, no DOM, no clock, no cursor. Replaying the same event log into a fresh
// store gives the same store, gives the same store. Everything the user does
// (playhead, focus, inspection) is the session's; everything derived (caches, payload states) is owned elsewhere
// and keyed on these records by identity, so the arrays stored here must never be re-wrapped.
import {KINDS, PROBE_TRACK} from "../stream/schema.js";
import {newLane, laneIndexOf, laneOfEvent, reindexLanes} from "./lanes.js";

export function createStore() {
  return {
    meta: null, meshres: {}, done: false,
    tsMax: null, tsDone: null,                 // capture clock: latest event, and the done event
    scopes: {0: {parent: -1, depth: 0, label: "main"}}, curScope: 0,
    lanes: [newLane(0, "main", -1, 0)], laneOf: {0: 0},
    topo: {}, field: {}, fieldHist: {}, lastField: null, samples: {},
    steps: [], stepMap: {},
    charts: [], genuscuts: [], complexes: [], hoist: {},
    atlas: null, atlasCharts: {}, xfer: {},
    listeners: {frame: [], lane: []}            // (lane) when a frame lands on it; (lane, index) when a new job lane appears
  };
}

// Back to empty in place, keeping the listeners: for a host that replays another capture into the same page's store

export function onStore(st, kind, fn) { st.listeners[kind].push(fn); }
function emit(st, kind, a, b) { for(const fn of st.listeners[kind]) fn(a, b); }

// Steps key on (scope, local step index). Tagged events name their scope; untagged ones (old streams, blob replays)
// fall back to the stream-order scope.
function step(st, i, e, origin) {
  const sc = e && e.scope != null ? e.scope : (origin && origin.scope != null ? origin.scope : st.curScope);
  const key = sc + ":" + i; let g = st.stepMap[key];
  if(g == null) { g = st.steps.length; st.stepMap[key] = g; st.steps.push(null); }
  if(!st.steps[g]) st.steps[g] = {n: 0, cands: [], selected: -1, verdict: null, scope: sc, local: i};
  return st.steps[g];
}

function candSlot(stp, i) {
  while(stp.cands.length <= i) stp.cands.push(null);
  if(!stp.cands[i]) stp.cands[i] = {iters: []};
  if(!stp.cands[i].iters) stp.cands[i].iters = [];
  return stp.cands[i];
}

function onScope(st, e) {
  st.scopes[e.id] = {parent: e.parent, depth: e.depth, label: e.label, ts: e.ts, chart: e.chart};
  // A partition root (old streams: by label; new ones: a child names its chart) makes its children the lanes
  const isRoot = (e.parent == null || e.parent < 0) && typeof e.label === "string" && e.label.startsWith("partitions (");
  const chartChild = e.chart != null && e.parent != null && st.scopes[e.parent];
  if(isRoot || chartChild) {
    const root = isRoot ? e.id : e.parent; st.scopes[root].partition = true;
    for(const l of st.lanes) { if(l.scope === root || l.scope === 0) l.pipeline = true; }
    reindexLanes(st);
  }
  st.curScope = e.id;
  const li = laneIndexOf(st, e.id);
  emit(st, "lane", st.lanes[li], li);
}

function onField(st, e, origin) {
  const fd = {ndof: e.ndof, res: e.res, leaves: e.leaves || null, leafdepth: e.leafdepth || null, cuts: e.cuts || null,
    cutg: e.cutg || null,                            // per-quad flag: 1 = collar, 2 = insulation box
    latdepth: e.latdepth != null ? e.latdepth : null, // lattice subdivision depth (res probe)
    nmasters: e.nmasters != null ? e.nmasters : null, // master-DOF count after coupling
    deadverts: e.deadverts || null,                  // off-grid insulation: field UNDEFINED at these verts
    deadtris: e.deadtris || null,                    // ... and for these triangles' operators
    bin: e.bin, vdof: null, fvox: null, cidx: null, vw: null, gmat: null, nrm: null, rr: null,
    frame: laneOfEvent(st, e, origin).frames.length};   // takes effect at its lane's next timeline frame
  st.field[e.topo] = fd; st.lastField = fd;             // latest per topo (non-playhead modes); history for the playhead
  (st.fieldHist[e.topo] || (st.fieldHist[e.topo] = [])).push(fd);
}

// origin = {kind: "stream"} for the live log, {kind: "blob", scope} for a candidate's replayed events.
// Returns the payload the event announced, {rec, kind}, when the host should fetch it right away (fields, samples,
// chart corner U, projection assets; frames and transfer halves stay lazy).
export function applyEvent(st, e, origin) {
  if(e.ts != null && (st.tsMax == null || e.ts > st.tsMax)) st.tsMax = e.ts;
  let eager = null;
  switch(e.t) {
    case KINDS.scope: onScope(st, e); break;
    case KINDS.scopeEnd: {
      const sc = st.scopes[e.id]; if(sc) sc.tsEnd = e.ts;
      const li = st.laneOf[e.id]; if(li != null && st.lanes[li].scope === e.id) st.lanes[li].tsEnd = e.ts;
      break; }
    case KINDS.meta: st.meta = e; break;
    case KINDS.meshres: st.meshres[e.stage] = {V: e.V, F: e.F}; break;
    case KINDS.topology: st.topo[e.id] = {rest: e.rest, F: e.F}; break;
    case KINDS.samples:   // ACTUAL quadrature points, binary
      st.samples[e.topo] = {n: e.n, bin: e.bin, pos: null}; eager = {rec: st.samples[e.topo], kind: "samples"}; break;
    case KINDS.field: onField(st, e, origin); eager = {rec: st.field[e.topo], kind: "field"}; break;
    case KINDS.genuscut: st.genuscuts.push(e); break;
    case KINDS.chart: st.charts.push(e); break;        // partition chart (topo registered separately)
    case KINDS.complex: st.complexes.push(e); break;   // homology-complete 1-complex audit
    case KINDS.stepBegin: { const stp = step(st, e.step, e, origin); stp.n = e.n; if(stp.ts == null) stp.ts = e.ts; break; }
    case KINDS.baseline:
      step(st, e.step, e, origin).baseline = {v0: e.v0, joule0: e.joule0, sd0: e.sd0, pack0: e.pack0, thres: e.thres, packw: e.packw, K: e.K}; break;
    case KINDS.candidate: {   // LIGHTWEIGHT: verdict + seam + score breakdown; the geometry stays behind its blob key
      const stp = step(st, e.step, e, origin); while(stp.cands.length <= e.i) stp.cands.push(null);
      const prev = stp.cands[e.i], iters = prev && prev.iters ? prev.iters : [];
      stp.cands[e.i] = {seed: e.seed, score: e.score, valid: e.valid, reason: e.reason, seam: e.seam, joule: e.joule, sd: e.sd, pack: e.pack,
        geom: !!e.geom, blob: e.blob, fetched: false, iters};
      break; }
    case KINDS.selected: step(st, e.step, e, origin).selected = e.i; break;
    case KINDS.verdict: { const stp = step(st, e.step, e, origin); if(stp.tsDone == null) stp.tsDone = e.ts;
      stp.verdict = {accepted: e.accepted, reason: e.reason, joule_before: e.joule_before, joule_after: e.joule_after}; break; }
    case KINDS.iter:
      if(e.track === PROBE_TRACK) candSlot(step(st, e.step, e, origin), e.cand).iters.push(e);
      else { const L = laneOfEvent(st, e, origin); L.frames.push(e); emit(st, "frame", L); }
      break;
    case KINDS.cutpath:   // the 3D cut path for the inset
      candSlot(step(st, e.step, e, origin), e.cand).cutpath = {growth: e.growth, connector: e.connector, faces: e.faces, membrane: e.membrane}; break;
    case KINDS.hoist: st.hoist[e.scope] = e; break;    // per-scope kept-vs-hoisted (this solve's mesh + child ids)
    case KINDS.atlas:                                  // final packed atlas (uv+rest, tris, per-vert chart)
      e.uv = Float32Array.from(e.uv); e.tris = Int32Array.from(e.tris);
      if(e.rest) { e.rest = Float32Array.from(e.rest); st.topo.atlas = {rest: e.rest, F: e.tris}; }
      st.atlas = e; break;
    case KINDS.atlaschart: st.atlasCharts[e.chart] = {topo: e.topo, s: e.s, mn: e.mn, off: e.off, pmin: e.pmin, gs: e.gs, bin: e.bin, U: null};
      eager = {rec: st.atlasCharts[e.chart], kind: "cornerU"}; break;
    case KINDS.projassets: {                           // debug bake: read-fit U' + per-cell menu (inline sdf)
      let a = st.atlasCharts[e.chart]; if(!a) { a = {topo: e.topo, bin: -1, U: null}; st.atlasCharts[e.chart] = a; }
      a.proj = {res: e.res, s: e.s, pmin: e.pmin, ndof: e.ndof, cellPmin: e.cell_pmin, cellS: e.cell_s, cellN: e.cell_n, bin: e.bin};
      eager = {rec: a.proj, kind: "proj"};
      break; }
    case KINDS.xfer:                                   // one half of the UV back-transfer (geometry via /bin)
      st.xfer[e.part] = {topo: e.topo, nv: e.nv, nt: e.nt, nchart: e.nchart, split: e.split, inj: e.inj, bin: e.bin,
        xform: e.xform || null,   // per-chart {s,ox,oy}: pipeline-atlas -> final packed frame (fine event only)
        bytes: 16 + 12 * e.nt + (e.nchart > 1 ? 4 * e.nt : 0) + 20 * e.nv, F: null, chart: null, rest: null, uv: null};
      break;
    case KINDS.done: st.done = true; st.tsDone = e.ts != null ? e.ts : st.tsMax; break;
    default: break;                                    // unknown kinds are ignored
  }
  return eager;
}

// Structural = the decision log changes shape, so it is rebuilt on the next repaint. The iter stream, geometry
// (topology, field, samples, chart assets) and a candidate's cut path are not: the log reads them lazily.
const STRUCTURAL = new Set([KINDS.scope, KINDS.scopeEnd, KINDS.meshres, KINDS.genuscut, KINDS.chart, KINDS.complex, KINDS.hoist, KINDS.atlas,
  KINDS.xfer, KINDS.stepBegin, KINDS.candidate, KINDS.selected, KINDS.verdict, KINDS.done]);
export function isStructural(e) { return STRUCTURAL.has(e.t); }

export const CUT_COUNT = st => st.steps.filter(s => s && s.verdict && s.verdict.accepted).length;
