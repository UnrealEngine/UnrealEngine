"use strict";
// THE event contract between the solver's viz sinks and this viewer: the kinds the core emits, the routes they
// are served on, and the binary payload layouts (one decoder per layout). Nothing else in the viewer names an
// event kind literal or reads a DataView. A producer change lands here first.
//
// Every event is an object with "t" (kind) plus "ts" (capture seconds, spliced by the capture sink) and, under a
// scoped stage, "scope" (spliced by FScopeTagSink). Heavy arrays travel as binary payloads addressed by "bin".

export const KINDS = {
  meshres: "meshres",       // {stage: src|reduced, V, F}
  scope: "scope",           // {id, parent, depth, label, chart?}
  scopeEnd: "scope_end",    // {id}
  meta: "meta",             // {res, V, F, max_cuts, dim, K}
  topology: "topology",     // {id, rest[3V], F[3T]}
  samples: "samples",       // {topo, n, bin} -> SAMPLES payload
  field: "field",           // {topo, ndof, res, bin, notri?, leaves[[6]], leafdepth[], cuts[12q], cutg[q], deadverts[], deadtris[],
                            //  latdepth, nmasters} -> FIELD payload
  stepBegin: "step_begin",  // {step, n}
  baseline: "baseline",     // {step, v0, joule0, sd0, pack0, thres, packw, K}
  candidate: "candidate",   // {step, i, seed, valid, reason, score, joule?, sd?, pack?, seam[4s]?, geom?, blob?}; blob -> /cand replay
  selected: "selected",     // {step, i}
  verdict: "verdict",       // {step, accepted, reason, joule_before, joule_after}
  iter: "iter",             // {track, step, cand, topo, bin, it, E, dE, slen, g, joule, sd, K, atopo, round, refined, live,
                            //  phase?, reason?} -> FRAME payload
  cutpath: "cutpath",       // {step, cand, growth[[6]], connector[[6]], faces[[12]], membrane[[12]]}
  genuscut: "genuscut",     // {tag, seq, genus_before, genus_after, grid{...}, mesh{vrest,f,uv}, arc[[2]], membrane[{d,ax,i}]}
  complex: "complex",       // {tag, seq, pmin, finew, audit1, chi_fine, chi_mesh, nondisk, defect, genus, nodes[3N], segs[2S], arcs[2A],
                            //  gens[{len,cuttable,edges}]}
  chart: "chart",           // {i, n, topo, V, F}
  hoist: "hoist",           // {scope, uv, tris, hoisted[T], nislands}
  atlas: "atlas",           // {uv, rest, tris, chart}
  atlaschart: "atlaschart", // {chart, topo, s, mn[2], off[2], pmin[3], gs, bin} -> CORNER_U payload
  projassets: "projassets", // {chart, topo, res, s, pmin, ndof, cell_pmin, cell_s, cell_n, bin} -> PROJ payload
  xfer: "xfer",             // {part: coarse|fine, topo, nv, nt, nchart, split, inj, bin, xform[3c]?} -> MESH payload (bin < 0 = skipped)
  done: "done"              // {slits, joule_final?, seconds?} | {slits, islands}
};

export const ROUTES = {
  events: "/events",
  bin: id => `/bin?id=${id}`,
  cand: key => `/cand?key=${encodeURIComponent(key)}`
};

export const PROBE_TRACK = "probe";   // iter.track of a candidate's own relaxation (replayed from its blob)

// ---------- binary layouts ----------
// Each payload starts with u32 little-endian lengths, one per array, followed by the arrays in order.
function lengths(buf, n) { const dv = new DataView(buf), L = []; for(let i = 0; i < n; i++) L.push(dv.getUint32(4 * i, true)); return L; }

// FRAME: 6 float32 arrays; an empty channel decodes to null
function decodeFrame(buf) {
  const L = lengths(buf, 6); let off = 24;
  const take = n => { const a = new Float32Array(buf, off, n); off += 4 * n; return n ? a : null; };
  return {uv: take(L[0]), vpe: take(L[1]), U: take(L[2]), auv: take(L[3]), sdpe: take(L[4]), comb: take(L[5])};
}

// FIELD: 3 int32 arrays (vdof[8V], fvox[T], cidx[8T]) then 4 float32 arrays (vw[8V], gmat[24T], nrm[3T], rr[T])
function decodeField(buf) {
  const L = lengths(buf, 7); let off = 28;
  const ti = n => { const a = new Int32Array(buf, off, n); off += 4 * n; return a; };
  const tf = n => { const a = new Float32Array(buf, off, n); off += 4 * n; return a; };
  return {vdof: ti(L[0]), fvox: ti(L[1]), cidx: ti(L[2]), vw: tf(L[3]), gmat: tf(L[4]), nrm: tf(L[5]), rr: tf(L[6])};
}

// MESH (xfer halves): 2 int32 arrays (F[3T], chart[T]) then 2 float32 arrays (rest[3V], uv[2V]); chart is empty for one chart
function decodeMesh(buf) {
  const L = lengths(buf, 4); let off = 16;
  const ti = n => { const a = n ? new Int32Array(buf, off, n) : null; off += 4 * n; return a; };
  const tf = n => { const a = n ? new Float32Array(buf, off, n) : null; off += 4 * n; return a; };
  return {F: ti(L[0]), chart: ti(L[1]), rest: tf(L[2]), uv: tf(L[3])};
}

// PROJ (projection debug assets): u32 ndof2, ncell, nv2; f32 Uprime[ndof2]; f32 Vtilde[nv2]; per cell i32 vf, i32 method,
// 5 f32 scores, 5 length-prefixed f32 parameter vectors (identity 0, planar 4, sdf cx*cy*cz+3, skeleton 9, curvfit 18)
export function decodeProj(P, buf) {
  const dv = new DataView(buf);
  const ndof2 = dv.getUint32(0, true), ncell = dv.getUint32(4, true), nv2 = dv.getUint32(8, true);
  let off = 12;
  P.Uprime = new Float32Array(buf, off, ndof2); off += 4 * ndof2;
  P.Vtilde = new Float32Array(buf, off, nv2); off += 4 * nv2;
  const getVec = () => {
    const n = dv.getUint32(off, true); off += 4; const p = [];
    for(let k = 0; k < n; k++) { p.push(dv.getFloat32(off, true)); off += 4; }
    return p;
  };
  P.cells = new Map();
  for(let i = 0; i < ncell; i++) {
    const vf = dv.getInt32(off, true), m = dv.getInt32(off + 4, true); off += 8;
    const score = []; for(let k = 0; k < 5; k++) { score.push(dv.getFloat32(off, true)); off += 4; }
    const mp = []; for(let mm = 0; mm < 5; mm++) mp.push(getVec());
    P.cells.set(vf, {method: m, score, menuParams: mp});
  }
  P.res1 = P.res + 1;
}

// The payload kinds the store's records carry: which field names the bin id and how the bytes land on the record.
// stream/payload.js drives the fetch; an apply that throws marks the record unavailable.
export const PAYLOADS = {
  frame:   {apply(fr, buf) { Object.assign(fr, decodeFrame(buf)); }},
  field:   {apply(fd, buf) { Object.assign(fd, decodeField(buf)); }},
  samples: {apply(sd, buf) { sd.pos = new Float32Array(buf); }},                                  // float32 xyz triples
  cornerU: {apply(a, buf) { a.U = new Float32Array(buf); }},                                       // the chart's corner U, 2 per dof
  mesh:    {apply(x, buf) { Object.assign(x, decodeMesh(buf)); if(!(x.F && x.rest && x.uv)) throw new Error("incomplete mesh payload"); }},
  proj:    {apply(P, buf) { decodeProj(P, buf); }}
};
