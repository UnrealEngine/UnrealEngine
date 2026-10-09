"use strict";

// One lane per top-level job (a partition chart, or the lone main solve). Every lane owns its own
// main-timeline frames and playhead; M.frames / M.playhead below resolve to the FOCUSED lane, so the
// stage, ribbon, inset and transport keep reading them unchanged.
function newLane(scope,label,chart,ts){return {scope,label,chart,ts:ts!=null?ts:0,tsEnd:null,frames:[],playhead:0,pipeline:false};}

export const M = {
  meta:null, topo:{}, field:{}, steps:[], status:"connecting", done:false, t0:0, tDone:0,
  scopes:{0:{parent:-1,depth:0,label:"main"}}, curScope:0, stepMap:{},
  lanes:[newLane(0,"main",-1,0)], laneOf:{0:0}, focusLane:0, tsMax:0,
  hoist:{}, atlas:null, atlasCharts:{}, bigView:null, xfer:{},
  // NEW (res probe): {src:{V,F}, reduced:{V,F}} from the meshres/srcmesh/reduced events
  meshres:{},
  // per-topo field snapshots in stream order; each carries .frame = the lane-timeline frame it took effect at
  fieldHist:{},
  grid:null, cutsets:[], genuscuts:[],
  // partition charts: {i,n,topo,V,F} per component piece; topo indexes M.topo (full geometry)
  charts:[],
  // 1-complex audits (one per ledger build): {tag,seq,pmin,finew,audit1,chi_*,nodes,segs,arcs,gens}
  complexes:[],
  // playback + inspect cursor (the modes read these; enterCandidate writes them)
  inspect:null,       // {step, cand} when inspecting a step/candidate, else null
  playing:false, speed:1,
  logDirty:true,      // the decision log is rebuilt only on STRUCTURAL change, never on the iter stream
};

export function focusedLane(){return M.lanes[M.focusLane]||M.lanes[0];}
Object.defineProperty(M,"frames",{get(){return focusedLane().frames;},enumerable:true});
Object.defineProperty(M,"playhead",{get(){return focusedLane().playhead;},set(v){focusedLane().playhead=v;},enumerable:true});

let _onChange=null;
export function notifyChange(structural){ if(structural)M.logDirty=true; if(_onChange)_onChange(!!structural); }

export function resetModel(){
  M.meta=null; M.topo={}; M.field={}; M.lastField=null; M.steps.length=0;
  M.status="connecting"; M.done=false; M.t0=0; M.tDone=0;
  M.scopes={0:{parent:-1,depth:0,label:"main"}}; M.curScope=0; M.stepMap={};
  M.lanes=[newLane(0,"main",-1,0)]; M.laneOf={0:0}; M.focusLane=0; M.tsMax=0;
  M.hoist={}; M.atlas=null; M.atlasCharts={}; M.bigView=null; M.xfer={};
  M.meshres={}; M.fieldHist={}; M.grid=null; M.cutsets=[]; M.genuscuts=[]; M.charts=[]; M.complexes=[];
  M.wzero=undefined; M.samples=undefined;
  M.inspect=null; M.playing=false; M.speed=1; M.logDirty=true;
}

// ---------- lanes ----------
// The lane a scope belongs to: climb to the top-level scope; under a partition root the lane is the
// chart scope directly below it (the root itself is the pipeline lane), else the top scope is the lane.
function topPath(sid){
  const path=[]; let s=sid, guard=0;
  while(s!=null && M.scopes[s] && guard++<64){path.push(s); const p=M.scopes[s].parent; if(p==null||p<0||!M.scopes[p])break; s=p;}
  return path;   // [sid, parent, ..., top]
}
export function laneIndexOf(sid){
  if(sid==null)sid=M.curScope;
  const cached=M.laneOf[sid]; if(cached!=null)return cached;
  const path=topPath(sid); if(!path.length)return M.focusLane;
  const top=path[path.length-1], topSc=M.scopes[top];
  let root=top;
  if(topSc&&topSc.partition){ if(path.length<2){M.laneOf[sid]=pipelineLane();return M.laneOf[sid];} root=path[path.length-2]; }
  let idx=M.lanes.findIndex(l=>l.scope===root);
  if(idx<0){const sc=M.scopes[root]||{}; M.lanes.push(newLane(root,sc.label||("scope "+root),sc.chart!=null?sc.chart:-1,sc.ts)); idx=M.lanes.length-1; sortLanes();
    idx=M.lanes.findIndex(l=>l.scope===root);}
  M.laneOf[sid]=idx; return idx;
}
function pipelineLane(){let idx=M.lanes.findIndex(l=>l.pipeline); if(idx<0){idx=0;M.lanes[0].pipeline=true;} return idx;}
// Chart lanes in chart order, the pipeline lane (if any) last; focus follows its lane object across the re-sort.
function sortLanes(){
  const focused=M.lanes[M.focusLane];
  M.lanes.sort((a,b)=>(a.pipeline?1:0)-(b.pipeline?1:0)||(a.chart-b.chart)||(a.ts-b.ts));
  M.laneOf={}; M.lanes.forEach((l,i)=>{M.laneOf[l.scope]=i;});
  M.focusLane=Math.max(0,M.lanes.indexOf(focused));
}
export function jobLanes(){return M.lanes.filter(l=>!l.pipeline);}
export function setFocusLane(idx){
  if(idx==null||idx<0||idx>=M.lanes.length||idx===M.focusLane)return;
  M.focusLane=idx; M.inspect=null; M.bigView=null; M.playing=false; M.logDirty=true;
  const L=focusedLane(); if(L.playhead>=L.frames.length)L.playhead=Math.max(0,L.frames.length-1);
  notifyChange(true);
}
function laneOfEvent(e){return M.lanes[laneIndexOf(e.scope!=null?e.scope:M.curScope)];}
function noteTs(e){if(e.ts!=null&&e.ts>M.tsMax)M.tsMax=e.ts;}

export function curFrames(){ if(M.inspect&&M.inspect.cand!=null){const st=M.steps[M.inspect.step];
  const c=st&&st.cands[M.inspect.cand];return c&&c.iters?c.iters:[];} return M.frames; }

// The field snapshot in force at lane-timeline frame i: the solver re-emits one only when the lattice
// changes (refine), right before the first frame solved on it, so it is the last snapshot with frame<=i.
export function fieldAt(tid,i){
  const H=tid!=null?M.fieldHist[tid]:null;
  if(!H||!H.length)return tid!=null?(M.field[tid]||null):null;
  let k=H.length-1; while(k>0&&H[k].frame>i)k--;
  return H[k]; }
// The snapshot behind the frame on screen. A candidate's probe track is replayed after the fact, so its
// snapshots carry no usable frame index; it keeps the latest one for its own topology.
export function curField(tid){
  if(tid==null)return null;
  if(M.inspect&&M.inspect.cand!=null)return M.field[tid]||null;
  return fieldAt(tid,M.playhead); }

export function loadBin(id){
  return fetch(`/bin?id=${id}`).then(r=>{if(!r.ok)throw new Error("bin "+r.status);return r.arrayBuffer();});
}
export function unpackFrameBin(buf){
  const dv=new DataView(buf), n0=dv.getUint32(0,true),n1=dv.getUint32(4,true),
    n2=dv.getUint32(8,true),n3=dv.getUint32(12,true),n4=dv.getUint32(16,true),n5=dv.getUint32(20,true);
  let off=24;
  const take=n=>{const a=new Float32Array(buf,off,n);off+=4*n;return n?a:null;};
  return {uv:take(n0),vpe:take(n1),U:take(n2),auv:take(n3),sdpe:take(n4),comb:take(n5)};}
function _applyFrameBin(fr,buf){const d=unpackFrameBin(buf);
  fr.uv=d.uv;fr.vpe=d.vpe;fr.U=d.U;fr.auv=d.auv;fr.sdpe=d.sdpe;fr.comb=d.comb;fr._bs=2;}
export function loadFrameBin(fr){                   // returns true if ready now, else kicks a fetch
  if(!fr||fr.bin==null)return true;                 // no binary side-channel (shouldn't happen)
  if(fr._bs===2)return true;
  if(fr._bs===1)return false;                        // already in flight
  fr._bs=1;
  loadBin(fr.bin).then(buf=>{_applyFrameBin(fr,buf);
      // only repaint if this is still the frame on screen (avoid thrashing during fast scrub)
      if(curFrames()[M.playhead]===fr)notifyChange(false);})
    .catch(err=>{fr._bs=0;console.error("frame bin fetch failed",err);});
  return false;}
export function ensureFrameBin(fr){
  return new Promise(res=>{
    if(!fr||fr.bin==null||fr._bs===2){res();return;}
    fr._bs=1;
    loadBin(fr.bin).then(buf=>{_applyFrameBin(fr,buf);res();})
      .catch(err=>{fr._bs=0;console.error("cand frame bin fetch failed",err);res();});
  });}

export async function enterCandidate(si,ci){
  const c = M.steps[si] && M.steps[si].cands[ci];
  if(c && c.geom && !c.fetched){
    c.fetched=true;
    try{
      const url = c.blob!=null ? `/cand?key=${encodeURIComponent(c.blob)}` : `/cand?step=${si}&i=${ci}`;
      const r = await fetch(url);
      const evs = await r.json();
      // replayed blob events carry no scope tag: attribute them to the step's scope
      const savedScope = M.curScope; M.curScope = (M.steps[si] && M.steps[si].scope!=null) ? M.steps[si].scope : M.curScope;
      if(Array.isArray(evs)){ for(const ev of evs){ try{ onEvent(ev); }catch(e){ console.error("cand replay ev failed",ev&&ev.t,e); } } }
      M.curScope = savedScope;
    }catch(err){ c.fetched=false; console.error("candidate fetch failed",err); }
  }
  if(c && c.iters && c.iters.length){ for(const fr of c.iters) await ensureFrameBin(fr); }
  const st=M.steps[si]; if(st){const li=laneIndexOf(st.scope); if(li!==M.focusLane)M.focusLane=li;}
  M.inspect={step:si,cand:ci};M.playing=false;
  M.playhead=Math.max(0,curFrames().length-1);notifyChange(true);}

// Steps key on (scope, local step index). Tagged events name their scope; untagged ones (old streams,
// blob replays) fall back to the stream-order scope.
function step(i,e){const sc=(e&&e.scope!=null)?e.scope:M.curScope;const key=sc+":"+i;let g=M.stepMap[key];
  if(g==null){g=M.steps.length;M.stepMap[key]=g;M.steps.push(null);}
  if(!M.steps[g])M.steps[g]={n:0,cands:[],selected:-1,verdict:null,scope:sc,local:i};
  return M.steps[g];}

export function onEvent(e){
  if(!M.t0)M.t0=performance.now();   // wall-clock start: first streamed event ~ solve start (viewer launches with the solve)
  noteTs(e);
  if(e.t==="scope"){
    M.scopes[e.id]={parent:e.parent,depth:e.depth,label:e.label,ts:e.ts,chart:e.chart};
    // A partition root (old streams: by label; new ones: a child names its chart) makes its children the lanes
    const isRoot=(e.parent==null||e.parent<0)&&typeof e.label==="string"&&e.label.startsWith("partitions (");
    const chartChild=e.chart!=null&&e.parent!=null&&M.scopes[e.parent];
    if(isRoot||chartChild){
      const root=isRoot?e.id:e.parent; M.scopes[root].partition=true;
      for(const l of M.lanes){if(l.scope===root||l.scope===0)l.pipeline=true;}
      M.laneOf={}; M.lanes.forEach((l,i)=>{M.laneOf[l.scope]=i;});}
    M.curScope=e.id; const li=laneIndexOf(e.id);
    // first job lane: leave the empty pipeline lane for it
    if(!M.lanes[li].pipeline&&M.lanes[M.focusLane]&&M.lanes[M.focusLane].pipeline&&!M.lanes[M.focusLane].frames.length){M.focusLane=li;}
    M.logDirty=true;}
  else if(e.t==="scope_end"){const sc=M.scopes[e.id];if(sc){sc.tsEnd=e.ts;}const li=M.laneOf[e.id];if(li!=null&&M.lanes[li].scope===e.id)M.lanes[li].tsEnd=e.ts;M.logDirty=true;}
  else if(e.t==="meta"){M.meta=e;}   // the bar readout is app.js's job now (res probe), not the model's
  else if(e.t==="meshres"){M.meshres[e.stage]={V:e.V,F:e.F};M.logDirty=true;}
  else if(e.t==="srcmesh"){M.meshres.src={V:e.V,F:e.F};M.logDirty=true;}
  else if(e.t==="reduced"){M.meshres.reduced={V:e.V,F:e.F};M.logDirty=true;}
  else if(e.t==="topology"){M.topo[e.id]={rest:e.rest,F:e.F};}
  else if(e.t==="wzero"){if(!M.wzero)M.wzero={};M.wzero[e.topo]=new Set(e.tris);notifyChange(false);}   // TRUE solver w=0 set
  else if(e.t==="samples"){                        // ACTUAL quadrature points (binary float32 xyz triples)
    M.samples=M.samples||{};const sd={n:e.n,pos:null};M.samples[e.topo]=sd;
    if(e.bin!=null){loadBin(e.bin)
      .then(buf=>{sd.pos=new Float32Array(buf);notifyChange(false);}).catch(err=>console.error("samples bin",err));}}
  else if(e.t==="field"){                          // operator arrays are BINARY (GET /bin?id=bin)
    const fd={ndof:e.ndof,res:e.res,leaves:e.leaves||null,leafdepth:e.leafdepth||null,cuts:e.cuts||null,
              cutg:e.cutg||null,                           // per-quad flag: 1 = collar, 2 = insulation box
              latdepth:e.latdepth!=null?e.latdepth:null,   // lattice subdivision depth (res probe)
              nmasters:e.nmasters!=null?e.nmasters:null,   // master-DOF count after coupling
              deadverts:e.deadverts||null,                 // off-grid insulation: field UNDEFINED at these verts
              deadtris:e.deadtris||null,                   // ... and for these triangles' operators
              vdof:null,fvox:null,cidx:null,vw:null,gmat:null,nrm:null,rr:null,_bs:0,
              frame:laneOfEvent(e).frames.length};         // takes effect at its lane's next timeline frame
    M.field[e.topo]=fd; M.lastField=fd;            // latest per topo (non-playhead modes); history for the playhead
    (M.fieldHist[e.topo]||(M.fieldHist[e.topo]=[])).push(fd);
    if(e.bin!=null){fd._bs=1;
      loadBin(e.bin)
        .then(buf=>{const dv=new DataView(buf);   // 7 u32 lengths, then 3 int32 + 4 float32 arrays
          const L=[];for(let i=0;i<7;i++)L.push(dv.getUint32(4*i,true));let off=28;
          const ti=n=>{const a=new Int32Array(buf,off,n);off+=4*n;return a;};
          const tf=n=>{const a=new Float32Array(buf,off,n);off+=4*n;return a;};
          fd.vdof=ti(L[0]);fd.fvox=ti(L[1]);fd.cidx=ti(L[2]);
          fd.vw=tf(L[3]);fd.gmat=tf(L[4]);fd.nrm=tf(L[5]);fd.rr=tf(L[6]);fd._bs=2;notifyChange(false);})
        .catch(err=>{fd._bs=0;console.error("field bin fetch failed",err);});}}
  else if(e.t==="genuscut"){M.genuscuts.push(e);M.grid=e.grid||M.grid;M.logDirty=true;}
  else if(e.t==="grid"){M.grid=e;M.logDirty=true;}
  else if(e.t==="cutset"){M.cutsets.push(e);M.logDirty=true;}
  else if(e.t==="chart"){M.charts.push(e);M.logDirty=true;}   // partition chart (topo registered separately)
  // Homology-complete 1-complex audit: nodes/segs/arcs in fine-lattice coords + audits + generators.
  else if(e.t==="complex"){M.complexes.push(e);M.logDirty=true;}
  else if(e.t==="step_begin"){const st=step(e.step,e);st.n=e.n;if(st.ts==null)st.ts=e.ts;}
  else if(e.t==="baseline"){const st=step(e.step,e);st.baseline={v0:e.v0,joule0:e.joule0,sd0:e.sd0,pack0:e.pack0,thres:e.thres,packw:e.packw,K:e.K};}
  else if(e.t==="candidate"){const st=step(e.step,e);while(st.cands.length<=e.i)st.cands.push(null);
    const prev=st.cands[e.i],iters=prev&&prev.iters?prev.iters:[];   // LIGHTWEIGHT: verdict + seam + score breakdown.
    st.cands[e.i]={seed:e.seed,score:e.score,valid:e.valid,reason:e.reason,seam:e.seam,
                   joule:e.joule,sd:e.sd,pack:e.pack,                                         // score breakdown
                   geom:!!e.geom,blob:e.blob,fetched:false,iters};}                        // blob = globally-unique key (scope-proof)
  else if(e.t==="selected"){step(e.step,e).selected=e.i;}
  else if(e.t==="verdict"){const stv=step(e.step,e);if(stv.tsDone==null)stv.tsDone=e.ts;stv.verdict={accepted:e.accepted,reason:e.reason,joule_before:e.joule_before,joule_after:e.joule_after};}
  else if(e.t==="iter"){
    if(e.track==="probe"){const st=step(e.step,e);while(st.cands.length<=e.cand)st.cands.push(null);
      if(!st.cands[e.cand])st.cands[e.cand]={iters:[]};if(!st.cands[e.cand].iters)st.cands[e.cand].iters=[];
      st.cands[e.cand].iters.push(e);}
    else{const L=laneOfEvent(e);L.frames.push(e);
      if(!M.inspect && !M.playing && (L.playhead>=L.frames.length-2)) L.playhead=L.frames.length-1;}}  // follow live, per lane
  else if(e.t==="cutpath"){const st=step(e.step,e);while(st.cands.length<=e.cand)st.cands.push(null);
    if(!st.cands[e.cand])st.cands[e.cand]={iters:[]};
    st.cands[e.cand].cutpath={growth:e.growth,connector:e.connector,faces:e.faces,membrane:e.membrane};}   // 3D cut path for the inset
  else if(e.t==="hoist"){M.hoist[e.scope]=e;M.logDirty=true;}   // per-scope kept-vs-hoisted (this solve's mesh + child ids)
  else if(e.t==="atlas"){                                 // final packed atlas (uv+rest, tris, per-vert chart)
    e.uv=Float32Array.from(e.uv);e.tris=Int32Array.from(e.tris);
    if(e.rest){e.rest=Float32Array.from(e.rest);M.topo.atlas={rest:e.rest,F:e.tris};}
    M.atlas=e;M.logDirty=true;}
  else if(e.t==="atlaschart"){                            // per-chart field+U+transform+grid for project mode
    const a={topo:e.topo,s:e.s,mn:e.mn,off:e.off,pmin:e.pmin,gs:e.gs,U:null,_bs:0};M.atlasCharts[e.chart]=a;
    if(e.bin!=null){a._bs=1;loadBin(e.bin)
      .then(buf=>{a.U=new Float32Array(buf);a._bs=2;notifyChange(false);}).catch(()=>{a._bs=0;});}}
  else if(e.t==="projassets"){                           // debug bake: read-fit U' + per-cell menu (inline sdf)
    let a=M.atlasCharts[e.chart]; if(!a){a={topo:e.topo,U:null,_bs:0};M.atlasCharts[e.chart]=a;}
    a.proj={res:e.res,s:e.s,pmin:e.pmin,ndof:e.ndof,
            cellPmin:e.cell_pmin,cellS:e.cell_s,cellN:e.cell_n,_bs:1};
    // The decode is projection.js's (it owns the cell schema); the raw buffer is parked until then.
    if(e.bin!=null)loadBin(e.bin)
      .then(buf=>{a.proj.raw=buf;a.proj._bs=1;notifyChange(false);}).catch(()=>{a.proj._bs=0;});}
  else if(e.t==="xfer"){                                 // one half of the UV back-transfer (geometry via /bin)
    M.xfer[e.part]={topo:e.topo,nv:e.nv,nt:e.nt,nchart:e.nchart,split:e.split,inj:e.inj,bin:e.bin,
      xform:e.xform||null,   // per-chart {s,ox,oy}: pipeline-atlas -> final packed frame (fine event only)
      bytes:16+12*e.nt+(e.nchart>1?4*e.nt:0)+20*e.nv, F:null,chart:null,rest:null,uv:null,_bs:0};
    M.logDirty=true;}
  else if(e.t==="done"){M.done=true;M.tDone=performance.now();closeStream();}   // freeze compute time; stop auto-reconnect
  if(e.t==="step_begin"||e.t==="candidate"||e.t==="selected"||e.t==="verdict"||e.t==="done")M.logDirty=true;
}

// ---------- transport ----------
let es=null, pending=false, lostTimer=0;
export function schedule(){if(pending)return;pending=true;
  requestAnimationFrame(()=>{pending=false;if(_onChange)_onChange(M.logDirty);});}
export function closeStream(){try{if(es)es.close();}catch(_){}
  if(lostTimer){clearTimeout(lostTimer);lostTimer=0;}}
export function connect(onChange){
  _onChange=onChange;
  es=new EventSource("/events");
  const alive=()=>{if(lostTimer){clearTimeout(lostTimer);lostTimer=0;}
    if(M.status==="lost"||M.status==="connecting"){M.status="live";schedule();}};
  es.onopen=alive;
  es.onmessage=ev=>{alive();try{onEvent(JSON.parse(ev.data));}catch(err){console.error(err,ev.data);}schedule();};
  es.onerror=()=>{if(M.done||lostTimer)return;
    lostTimer=setTimeout(()=>{lostTimer=0;
      if(!M.done&&(!es||es.readyState!==EventSource.OPEN)){M.status="lost";schedule();}},3000);};
  return es;
}
