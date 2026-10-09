"use strict";

import {M, schedule} from "../model.js";
import {makeCamera, makeView, applyWheelZoom, fitView, pickMeshAt, radiusFrom} from "../core/math.js";
import {resizeAndClear} from "../core/gl.js";
import {drawVoxels} from "../components/voxelview.js";
import {createMeshPanel, drawHealthOverlays} from "../components/meshview.js";
import {centerLabel, hairline} from "../core/draw2d.js";
import {buildDofMap, gridRoot, cutRects, cutQuads, leafCutDist, dijkstraCSR, bfsFlood, routeAll} from "../components/dofmap.js";
import {PAL, hexA} from "../core/ramps.js";

const NUM=new Intl.NumberFormat("en-US");
// source stays ASCII; the glyphs the readouts print live here as escapes
const ARROW="\u2192", MID="  \u00b7  ";

// ---------- palette (documented in 02-Module-API.md) ----------
const C_ARC="#ff3030", C_ARC_HALO="rgba(0,0,0,.6)";
const C_GENUS_FILL="rgba(255,145,36,.30)", C_GENUS_LINE="rgba(255,145,36,.88)";
const C_SEAM_FILL="rgba(157,107,255,.30)", C_SEAM_LINE="rgba(157,107,255,.90)";
const C_ALLCUT_FILL="rgba(124,144,164,.10)", C_ALLCUT_LINE="rgba(124,144,164,.38)";
const C_COUPLED="#7f95a3", C_SPLIT="#ff4444", C_TETHER="rgba(255,136,136,.85)";
const C_PATH="#ffd75e", C_PICKA="#4dff88", C_PICKB="#4dd2ff", C_HALO="rgba(0,229,255,.85)";
const C_WIRE="rgba(122,146,166,.34)";

// ---------- mode-local view state ----------
const cam=makeCamera(0.5,0.6);
const view=makeView();
let drag=null;                       // {x,y,x0,y0,t0,pan,moved}
let sel=-1, pinned=false;            // selected genuscut index; pinned = the user clicked a chip
let showWire=true, showArc=true, showMembrane=true, showAllCuts=false, showLeaves=false, showOthers=true;
let showComplex=true, showGens=true;   // the homology-complete 1-complex + its handle generators
let showCoupled=true, showSplit=true, showVs=false, showRoutes=false, showHealth=false;
let flowMode=false, flowDepth=4, halo=0;
let pickA=-1, pickB=-1, pairIdx=-1;
let route=null;                      // {path,length} for the current A/B pick
let flow=null;                       // {ea,eb,depth,max,src,phase}
let routes=null;                     // {lengths,pathPtr,pathNodes,severed,lo,hi,ev,pairA,pairB}
let routeMsg="click two DOFs to route the coupling path";
let panel=null, ui=null, chipsEl=null;
let _scr=null;                       // last draw's {ox,oy,s} -- ALL hit-testing maps through this
let raf=0, animT=0;
let drawSpectrum=null;               // components/hist.js, imported lazily (stub-guarded)
let worker=null, workToken=0, workProgress=null;

let _pc=null,_pcSig="";
let _rev=0;
function pathCache(sig){if(sig!==_pcSig){_pcSig=sig;_pc={};}return _pc;}
let _bmp=null,_bmpSig="";
function snapStatic(canvas){
  if(!_bmp)_bmp=document.createElement("canvas");
  if(_bmp.width!==canvas.width||_bmp.height!==canvas.height){_bmp.width=canvas.width;_bmp.height=canvas.height;}
  const bx=_bmp.getContext("2d");
  bx.clearRect(0,0,_bmp.width,_bmp.height);
  bx.drawImage(canvas,0,0);}

function prep(ev){
  if(ev._g&&ev._g.ev===ev)return ev._g;
  const grid=ev.grid||M.grid||null;
  const m=ev.mesh||{};
  const vr=m.vrest||[], f=m.f||[], uvs=m.uv||null;
  const rest=new Float32Array(3*vr.length);
  for(let i=0;i<vr.length;i++){rest[3*i]=vr[i][0];rest[3*i+1]=vr[i][1];rest[3*i+2]=vr[i][2];}
  const F=new Int32Array(3*f.length);
  for(let i=0;i<f.length;i++){F[3*i]=f[i][0];F[3*i+1]=f[i][1];F[3*i+2]=f[i][2];}
  let uv=null;
  if(uvs&&uvs.length===vr.length){uv=new Float32Array(2*uvs.length);
    for(let i=0;i<uvs.length;i++){uv[2*i]=uvs[i][0];uv[2*i+1]=uvs[i][1];}}
  const arc=ev.arc||[];
  const A=new Int32Array(2*arc.length);
  for(let i=0;i<arc.length;i++){A[2*i]=arc[i][0];A[2*i+1]=arc[i][1];}

  const G={ev,grid,mesh:{rest,F,uv},arc:A,map:null,root:0,fineW:1,
           memQuads:null,allQuads:null,fld:null,memFld:null,allFld:null,
           rects:null,leafDist:null,vs:null,fit:null};
  if(grid){
    const r=gridRoot(grid);
    G.root=r.root;G.fineW=r.fineW;G.rootConsistent=r.rootConsistent;
    G.map=buildDofMap(grid);
    const mem=ev.membrane&&ev.membrane.length?ev.membrane:null;
    G.memQuads=mem?cutQuads(mem,r.root,grid.pmin):new Float64Array(0);
    const allCuts=grid.cuts||[];
    const baseCuts=allCuts.filter(c=>!c.g), grownCuts=allCuts.filter(c=>c.g);
    G.allQuads=baseCuts.length?cutQuads(baseCuts,r.root,grid.pmin):new Float64Array(0);
    G.grownQuads=grownCuts.length?cutQuads(grownCuts,r.root,grid.pmin):new Float64Array(0);
    G.rects=cutRects(mem||baseCuts,r.root,grid.pmin);
    G.fld={leaves:grid.leafBox||null,leafdepth:grid.leafDepth||null,cuts:null,res:null};
    G.memFld={leaves:null,leafdepth:null,cuts:G.memQuads,res:null};
    G.allFld={leaves:null,leafdepth:null,cuts:G.allQuads,res:null};
    G.grownFld={leaves:null,leafdepth:null,cuts:G.grownQuads,res:null};}
  try{Object.defineProperty(ev,"_g",{value:G,enumerable:false,configurable:true});}catch(_){ev._g=G;}
  return G;}

function leafBB(G){
  if(G._lb)return G._lb;
  let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  const lb=G.grid&&G.grid.leafBox;
  if(lb)for(let i=0;i<lb.length;i++){const L=lb[i];if(!L)continue;
    for(let d=0;d<3;d++){if(L[d]<mn[d])mn[d]=L[d];if(L[3+d]>mx[d])mx[d]=L[3+d];}}
  G._lb=mn[0]>mx[0]?null:[mn[0],mn[1],mn[2],mx[0],mx[1],mx[2]];
  return G._lb;}
function fitBall(G){
  const b=meshBounds(G,G.mesh.rest);
  const c=[(b.mn[0]+b.mx[0])/2,(b.mn[1]+b.mx[1])/2,(b.mn[2]+b.mx[2])/2];
  let R=Math.max(radiusFrom(c,[b.mn[0],b.mn[1],b.mn[2],b.mx[0],b.mx[1],b.mx[2]]),1e-9);
  if(showLeaves){const lb=leafBB(G);if(lb)R=Math.max(R,radiusFrom(c,lb));}
  return {c,R};}

function meshBounds(holder,rest){
  if(holder._gbRest===rest)return holder._gb;
  let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  for(let i=0;i<rest.length;i+=3)for(let d=0;d<3;d++){const c=rest[i+d];if(c<mn[d])mn[d]=c;if(c>mx[d])mx[d]=c;}
  if(mn[0]>mx[0]){mn=[0,0,0];mx=[0,0,0];}
  holder._gb={mn,mx};holder._gbRest=rest;return holder._gb;
}
function ghostMeshes(){
  const out=[];
  if(M.charts.length){
    for(const c of M.charts){const t=M.topo[c.topo];
      if(t&&t.rest&&t.F)out.push({rest:t.rest,F:t.F,holder:t,ci:c.i});}
  }else{
    const evs=M.genuscuts;
    for(let i=0;i<evs.length;i++){
      if(i===sel)continue;
      const g=prep(evs[i]);
      if(g.mesh.F.length)out.push({rest:g.mesh.rest,F:g.mesh.F,holder:g,ev:i});}}
  return out;
}
function fitWith(G,ghosts){
  const fb=fitBall(G);
  for(const g of ghosts){const b=meshBounds(g.holder,g.rest);
    fb.R=Math.max(fb.R,radiusFrom(fb.c,[b.mn[0],b.mn[1],b.mn[2],b.mx[0],b.mx[1],b.mx[2]]));}
  return fb;
}

function prepComplex(C){
  if(C._c)return C._c;
  const pm=C.pmin||[0,0,0], fw=C.finew||1;
  const src=C.nodes||[], n=(src.length/3)|0;
  const nodes=new Float64Array(3*n);
  for(let i=0;i<3*n;i+=3){
    nodes[i]=pm[0]+src[i]*fw; nodes[i+1]=pm[1]+src[i+1]*fw; nodes[i+2]=pm[2]+src[i+2]*fw;}
  let cx=0,cy=0,cz=0;
  for(let i=0;i<3*n;i+=3){cx+=nodes[i];cy+=nodes[i+1];cz+=nodes[i+2];}
  const c={nodes,segs:Int32Array.from(C.segs||[]),arcs:Int32Array.from(C.arcs||[]),
           gens:C.gens||[],cen:n?[cx/n,cy/n,cz/n]:[0,0,0],ev:C};
  try{Object.defineProperty(C,"_c",{value:c,enumerable:false,configurable:true});}catch(_){C._c=c;}
  return c;}
function complexFor(G){
  const list=M.complexes;
  if(!list||!list.length)return null;
  const b=meshBounds(G,G.mesh.rest);
  const bc=[(b.mn[0]+b.mx[0])/2,(b.mn[1]+b.mx[1])/2,(b.mn[2]+b.mx[2])/2];
  const bR=Math.max(0.5*Math.hypot(b.mx[0]-b.mn[0],b.mx[1]-b.mn[1],b.mx[2]-b.mn[2]),1e-9);
  let best=null,bestD=1e30;
  for(let i=list.length-1;i>=0;i--){                // latest first; strict < keeps the latest on ties
    const c=prepComplex(list[i]);
    const d=Math.hypot(c.cen[0]-bc[0],c.cen[1]-bc[1],c.cen[2]-bc[2]);
    if(d<bestD){bestD=d;best=c;}}
  return bestD<=2*bR?best:null;                     // a far-away complex belongs to another component
}

const VS_CAP=4000;
function vsEdges(G){
  if(G.vs)return G.vs;
  const grid=G.grid, rows=(grid&&grid.prolong&&grid.prolong.rows)||[], m2s=(grid&&grid.masterToSlot)||[];
  const n=G.map?G.map.n:0, ea=[], eb=[];
  for(let s=0;s<rows.length&&s<n&&ea.length<VS_CAP;s++){
    const row=rows[s];
    if(!row||row.length<2)continue;                       // an identity row is not a virtual sample
    for(let k=0;k<row.length&&ea.length<VS_CAP;k++){
      const e=row[k];
      if(!e||!(Math.abs(e[1])>1e-9))continue;
      const t=m2s[e[0]];
      if(t==null||t<0||t>=n||t===s)continue;
      ea.push(t);eb.push(s);}}
  G.vs={ea:Int32Array.from(ea),eb:Int32Array.from(eb),phase:phases(ea.length)};
  return G.vs;}
function phases(n){const p=new Float64Array(n);for(let i=0;i<n;i++)p[i]=(i*0.6180339887)%1;return p;}

function resetForEvent(G){
  const n=G.map?G.map.n:0;
  if(pickA>=n)pickA=-1;                                   // picks persist by slot id where it still exists
  if(pickB>=n)pickB=-1;
  _rev++;
  route=null;flow=null;routes=null;workProgress=null;pairIdx=-1;
  routeMsg="click two DOFs to route the coupling path";
  if(pickA>=0&&pickB>=0)routeNow(G);
  if(showRoutes)startRoutes(G);
}
function syncSel(evs){
  if(!evs.length){sel=-1;return;}
  if(!pinned||sel<0||sel>=evs.length){                    // follow the stream until a chip is clicked
    const next=evs.length-1;
    if(next!==sel){sel=next;resetForEvent(prep(evs[sel]));buildChips();syncUI();}
  }
}
function selectEvent(i){
  const evs=M.genuscuts;
  if(i<0||i>=evs.length||i===sel)return;
  sel=i;pinned=true;
  resetForEvent(prep(evs[sel]));
  buildChips();syncUI();schedule();}

function routeNow(G){
  _rev++;
  if(!G.map||pickA<0||pickB<0){route=null;return;}
  const g=G.map.graph, pos=G.map.pos;
  route=dijkstraCSR(g,pickA,pickB);
  if(route)route.map=G.map;              // slot ids are only meaningful against the map they came from
  const straight=Math.hypot(pos[3*pickA]-pos[3*pickB],pos[3*pickA+1]-pos[3*pickB+1],pos[3*pickA+2]-pos[3*pickB+2]);
  if(!route){routeMsg="slot "+pickA+" "+ARROW+" "+pickB+": NO coupling path (fully severed)";return;}
  const cells=route.length/G.fineW;
  routeMsg="slot "+pickA+" "+ARROW+" "+pickB+": "+(route.path.length-1)+" hops, length "+route.length.toFixed(4)+
    " ("+cells.toFixed(2)+" cells)\n"+
    (straight<1e-9
      ? "SAME lattice corner (split pair): coupling detours the cut by "+route.length.toFixed(4)
      : "straight-line "+straight.toFixed(4)+"  detour x"+(route.length/Math.max(straight,1e-12)).toFixed(2));}

function nextSplitPair(G){
  if(!G.map)return;
  const fp=G.map.famPtr, fs=G.map.famSlots, nf=fp.length-1;
  if(!nf)return;
  pairIdx=(pairIdx+1)%nf;
  pickA=fs[fp[pairIdx]];
  pickB=fp[pairIdx]+1<fp[pairIdx+1]?fs[fp[pairIdx]+1]:pickA;
  routeNow(G);
  routeMsg="split family "+(pairIdx+1)+"/"+nf+"\n"+routeMsg;
  syncUI();schedule();}

// ---- ALL ROUTES: one route per split family, in a Worker so the UI never stalls ----
function startRoutes(G){
  if(!G.map)return;
  const fp=G.map.famPtr, fs=G.map.famSlots, nf=fp.length-1;
  if(!nf){routes={lengths:new Float64Array(0),pathPtr:new Int32Array(1),pathNodes:new Int32Array(0),
                  severed:0,lo:0,hi:0,ev:G.ev,pairA:new Int32Array(0),pairB:new Int32Array(0)};
    workProgress=null;syncUI();return;}
  const pairA=new Int32Array(nf), pairB=new Int32Array(nf);
  for(let i=0;i<nf;i++){pairA[i]=fs[fp[i]];pairB[i]=fp[i]+1<fp[i+1]?fs[fp[i]+1]:fs[fp[i]];}
  const g=G.map.graph, token=++workToken;
  workProgress={done:0,total:nf};
  const finish=res=>{
    if(token!==workToken)return;                          // a later event/toggle superseded this run
    let lo=Infinity,hi=-Infinity;
    for(let i=0;i<res.lengths.length;i++){const L=res.lengths[i];
      if(!isFinite(L))continue;if(L<lo)lo=L;if(L>hi)hi=L;}
    if(!isFinite(lo)){lo=0;hi=0;}
    routes={lengths:res.lengths,pathPtr:res.pathPtr,pathNodes:res.pathNodes,severed:res.severed,
            lo,hi,ev:G.ev,pairA,pairB};
    _rev++;workProgress=null;syncUI();schedule();};
  if(!worker&&typeof Worker!=="undefined"){
    try{worker=new Worker("/viewer/js/workers/routes.js",{type:"module"});}
    catch(err){worker=null;console.warn("routes worker unavailable, routing inline",err&&err.message);}}
  if(worker){
    worker.onmessage=e=>{const d=e.data||{};
      if(d.token!==workToken)return;
      if(d.t==="progress"){workProgress={done:d.done,total:d.total};syncUI();}
      else if(d.t==="done")finish(d);
      else if(d.t==="error"){console.error("routes worker",d.message);finish(routeAll(g,pairA,pairB,null));}};
    worker.onerror=err=>{console.error("routes worker failed",err&&err.message);
      try{worker.terminate();}catch(_){}
      worker=null;finish(routeAll(g,pairA,pairB,null));};
    worker.postMessage({cmd:"routes",token,rowptr:g.rowptr,edges:g.edges,w:g.w,pairA,pairB});
  }else{
    // No Worker (or it failed to construct): run it inline. Same routine, same numbers, one stall.
    finish(routeAll(g,pairA,pairB,(done,total)=>{workProgress={done,total};}));}
  syncUI();}

function stopRoutes(){
  workToken++;workProgress=null;
  if(worker){try{worker.terminate();}catch(_){}worker=null;}}

function chipLabel(ev,i){
  const tag=ev.tag||"genus", seq=ev.seq!=null?ev.seq:i;
  if(tag==="seam")return "seam #"+seq;
  const gb=ev.genus_before, ga=ev.genus_after;
  return "genus #"+seq+(gb!=null&&ga!=null?" g"+gb+ARROW+"g"+ga:"");}

function buildChips(){
  if(!chipsEl)return;
  const evs=M.genuscuts;
  chipsEl.innerHTML="";
  for(let i=0;i<evs.length;i++){
    const b=document.createElement("button");
    b.type="button";b.className="gchip"+(i===sel?" on":"")+(evs[i].tag==="seam"?" seam":"");
    b.textContent=chipLabel(evs[i],i);
    b.onclick=()=>selectEvent(i);
    chipsEl.appendChild(b);}
  chipsEl.style.display=evs.length?"flex":"none";}

function ensureUI(){
  if(ui)return ui;
  const host=document.querySelector(".stage");
  chipsEl=document.createElement("div");
  chipsEl.className="gchips";chipsEl.style.display="none";
  host.appendChild(chipsEl);

  const el=document.createElement("div");
  el.className="ppanel gpanel";
  el.style.display="none";
  el.innerHTML=
    '<div class="hd" data-drag>genus &middot; DOF map <span class="gsub"></span></div>'+
    '<div class="gsec">surface</div>'+
    '<div class="g2">'+
      '<label class="toggle" title="post-cut mesh wireframe"><input type="checkbox" data-t="wire" checked> wire</label>'+
      '<label class="toggle" title="ghost the other components for context"><input type="checkbox" data-t="others" checked> others</label>'+
      '<label class="toggle" title="mesh health overlays + panel"><input type="checkbox" data-t="health"> health</label>'+
    '</div>'+
    '<div class="gsec">this cut</div>'+
    '<div class="g2">'+
      '<label class="toggle" title="the mesh edges the cut actually tore"><input type="checkbox" data-t="arc" checked> tear arc</label>'+
      '<label class="toggle" title="this event\'s cut faces (membrane)"><input type="checkbox" data-t="mem" checked> membrane</label>'+
      '<label class="toggle" title="every cut accumulated on the grid, faint"><input type="checkbox" data-t="all"> all cuts</label>'+
    '</div>'+
    '<label title="highlight lattice leaves within N cells of the membrane">halo'+
      '<input type="range" class="rng" data-halo min="0" max="6" step="0.5" value="0"><b data-halov>off</b></label>'+
    '<div class="gsec">lattice &middot; arrangement</div>'+
    '<div class="g2">'+
      '<label class="toggle" title="octree leaf boxes (heavy at depth 8)"><input type="checkbox" data-t="leaves"> leaves</label>'+
      '<label class="toggle" title="the homology-complete 1-complex: segments + boundary arcs"><input type="checkbox" data-t="complex" checked> 1-complex</label>'+
      '<label class="toggle" title="handle generators (dashed = arc-contaminated, not cuttable)"><input type="checkbox" data-t="gens" checked> generators</label>'+
    '</div>'+
    '<div class="gsec">DOF layer</div>'+
    '<div class="g2">'+
      '<label class="toggle" title="DOFs still sharing a lattice corner"><input type="checkbox" data-t="coupled" checked> coupled</label>'+
      '<label class="toggle" title="split DOFs + the tethers pairing their family"><input type="checkbox" data-t="split" checked> split</label>'+
      '<label class="toggle" title="prolongation edges, animated master &rarr; slot (keeps a repaint loop alive)"><input type="checkbox" data-t="vs"> virt samples</label>'+
    '</div>'+
    '<div class="gsec">interrogate</div>'+
    '<label class="toggle" title="click a DOF to flood its couplings N hops out"><input type="checkbox" data-t="flow"> energy flow on click</label>'+
    '<label>flow depth<input type="range" class="rng" data-fdepth min="1" max="12" step="1" value="4">'+
      '<b data-fdepthv>4</b></label>'+
    '<label class="toggle" title="route every split family across the cut (worker)"><input type="checkbox" data-t="routes"> all split-pair routes</label>'+
    '<button type="button" class="pbtn" data-pair>next split pair '+ARROW+' route</button>'+
    '<button type="button" class="pbtn" data-clear>clear picks</button>'+
    '<div class="gread" data-read></div>'+
    '<div class="ghist" data-hist><div class="hwrap"><canvas id="genushist"></canvas></div>'+
      '<div class="histlbl" id="genushistlbl"></div></div>'+
    '<div class="plegend">'+
      '<div><i class="dc" style="background:'+C_SPLIT+'"></i>split DOF (decoupled)</div>'+
      '<div><i class="dc" style="background:'+C_COUPLED+'"></i>coupled DOF</div>'+
      '<div><i class="dc" style="background:rgba(39,200,216,.9)"></i>GrowCutCollar extension (grown face)</div>'+
      '<div><i class="dc" style="background:rgba(95,205,255,.9)"></i>1-complex segment (knife material)</div>'+
      '<div><i class="dc" style="background:rgba(120,220,140,.9)"></i>boundary arc (structure)</div>'+
      '<div><i class="dc" style="background:'+C_PATH+'"></i>route A'+ARROW+'B</div>'+
      '<div><i class="dc" style="background:#e0503a"></i>short route = suspected leak</div>'+
      '<div><i class="dc" style="background:#3399ff"></i>long route = honest detour</div>'+
    '</div>';
  host.appendChild(el);

  const q=s=>el.querySelector(s);
  const bind=(name,fn)=>{const cb=el.querySelector('[data-t="'+name+'"]');cb.onchange=()=>{fn(cb.checked);schedule();};};
  bind("wire",v=>showWire=v);
  bind("others",v=>showOthers=v);
  bind("arc",v=>showArc=v);
  bind("mem",v=>showMembrane=v);
  bind("all",v=>showAllCuts=v);
  bind("leaves",v=>showLeaves=v);
  bind("complex",v=>showComplex=v);
  bind("gens",v=>showGens=v);
  bind("coupled",v=>showCoupled=v);
  bind("split",v=>showSplit=v);
  bind("vs",v=>{showVs=v;syncAnim();});
  bind("health",v=>{showHealth=v;if(panel)panel.show(v);});
  bind("flow",v=>{flowMode=v;if(!v)flow=null;syncAnim();});
  bind("routes",v=>{showRoutes=v;
    if(v){const G=cur();if(G&&(!routes||routes.ev!==G.ev))startRoutes(G);}
    else stopRoutes();
    syncUI();});
  const hs=q("[data-halo]"), hv=q("[data-halov]");
  hs.oninput=()=>{halo=parseFloat(hs.value);hv.textContent=halo>0?halo+" cells":"off";schedule();};
  const fs=q("[data-fdepth]"), fv=q("[data-fdepthv]");
  fs.oninput=()=>{flowDepth=parseInt(fs.value,10);fv.textContent=String(flowDepth);
    if(flow){const G=cur();if(G)runFlow(G,flow.src);}schedule();};
  q("[data-pair]").onclick=()=>{const G=cur();if(G)nextSplitPair(G);};
  q("[data-clear]").onclick=()=>{pickA=pickB=-1;route=null;flow=null;pairIdx=-1;_rev++;
    routeMsg="click two DOFs to route the coupling path";syncAnim();syncUI();schedule();};

  // drag by the header, same idiom as the mesh-health panel
  const hd=q("[data-drag]");let dr=null;
  hd.addEventListener("pointerdown",e=>{dr={x:e.clientX,y:e.clientY,l:el.offsetLeft,t:el.offsetTop};
    hd.setPointerCapture(e.pointerId);e.preventDefault();});
  hd.addEventListener("pointermove",e=>{if(!dr)return;
    el.style.left=(dr.l+e.clientX-dr.x)+"px";el.style.top=(dr.t+e.clientY-dr.y)+"px";});
  hd.addEventListener("pointerup",()=>{dr=null;});
  hd.addEventListener("pointercancel",()=>{dr=null;});

  ui={el,read:q("[data-read]"),sub:q(".gsub"),hist:q("[data-hist]"),
      cb:name=>el.querySelector('[data-t="'+name+'"]')};
  return ui;}

function cur(){const evs=M.genuscuts;return sel>=0&&sel<evs.length?prep(evs[sel]):null;}

function syncUI(){
  if(!ui)return;
  const G=cur();
  ui.cb("wire").checked=showWire;ui.cb("others").checked=showOthers;
  ui.cb("arc").checked=showArc;ui.cb("mem").checked=showMembrane;
  ui.cb("all").checked=showAllCuts;ui.cb("leaves").checked=showLeaves;
  ui.cb("complex").checked=showComplex;ui.cb("gens").checked=showGens;
  ui.cb("coupled").checked=showCoupled;ui.cb("split").checked=showSplit;ui.cb("vs").checked=showVs;
  ui.cb("health").checked=showHealth;ui.cb("flow").checked=flowMode;ui.cb("routes").checked=showRoutes;
  const st=G&&G.map?G.map.stats:null;
  ui.sub.textContent=st?(NUM.format(st.slots)+" slots \u00b7 "+NUM.format(st.splitFamilies)+" split"):"";
  let msg=routeMsg;
  if(workProgress)msg="routing... "+workProgress.done+"/"+workProgress.total;
  else if(showRoutes&&routes){
    const nf=routes.lengths.length;
    msg=(nf-routes.severed)+" split-pair routes (red = short/suspect, blue = long/honest)"+
        (routes.severed?", "+routes.severed+" fully severed":"")+
        (routes.hi>routes.lo?"\nlength min "+routes.lo.toFixed(3)+"  max "+routes.hi.toFixed(3):"")+
        "\n"+routeMsg;}
  ui.read.textContent=msg;
  ui.hist.style.display=(showRoutes&&routes&&routes.lengths.length)?"block":"none";
  if(showRoutes&&routes&&drawSpectrum&&G){
    const vals=[];let mx=0;
    for(let i=0;i<routes.lengths.length;i++){const L=routes.lengths[i];
      if(!isFinite(L))continue;const c=L/G.fineW;vals.push(c);if(c>mx)mx=c;}
    try{drawSpectrum("genushist","genushistlbl",{vals,metric:"route cells",max:mx||1});}catch(_){}}}

function wantAnim(){
  const G=cur();
  if(!G||!G.map)return false;
  if(flowMode&&flow&&flow.ea.length)return true;
  return !!(showVs&&vsEdges(G).ea.length);}
function syncAnim(){
  if(mode._active&&wantAnim()){if(!raf)raf=requestAnimationFrame(tick);}
  else if(raf){cancelAnimationFrame(raf);raf=0;}}
function tick(){raf=0;animT=(typeof performance!=="undefined"?performance.now():Date.now())/1000;
  schedule();syncAnim();}

function runFlow(G,src){
  _rev++;
  if(!G.map||src<0){flow=null;return;}
  const r=bfsFlood(G.map.graph,src,Math.max(1,flowDepth));
  flow={ea:r.ea,eb:r.eb,depth:r.depth,max:Math.max(1,flowDepth),src,phase:phases(r.ea.length),map:G.map};
  routeMsg="energy flow from slot "+src+": "+r.ea.length+" couplings within "+flowDepth+" hops";
  syncAnim();}

function ensurePanel(){
  if(panel)return panel;
  panel=createMeshPanel({host:document.querySelector(".stage"),title:"mesh health",
    onChange:()=>{_rev++;schedule();}});   // threshold moves must invalidate the static-layer bitmap
  panel.el.style.left="auto";panel.el.style.right="12px";       // the genus panel owns the left corner
  return panel;}

function drawStatic(v,S){
  const {ev,G,map,ghosts,CX,PC,k,ox,oy,s,pr,SX,SY}=S;
  const mctx=v.mctx;
  v.clear();                                                   // full-redraw mode: always draws something
  if(v.glctx)resizeAndClear(v.glctx,v.w*v.dpr,v.h*v.dpr);      // GENUS is 2d-only

  mctx.save();
  mctx.translate(view.x,view.y);mctx.scale(k,k);
  mctx.lineJoin="round";mctx.lineCap="round";

  // ---- lattice leaves (off by default: at depth 8 they bury everything else) ----
  if(showLeaves&&G.fld&&G.fld.leaves)
    drawVoxels(v,cam,G.fld,{ctx:mctx,ox,oy,s,k,alpha:0.34,lineWidth:hairline(0.6,1,v.dpr),
      sig:_pcSig,cache:(G._dvcLeaves=G._dvcLeaves||{})});

  // ---- cut halo: leaves within N cells of the selected event's membrane ----
  if(halo>0&&G.fld&&G.fld.leaves&&G.rects&&G.rects.n){
    if(!G.leafDist)G.leafDist=leafCutDist(G.grid,G.rects,6*G.fineW);
    const maxD=halo*G.fineW, dist=G.leafDist;
    drawVoxels(v,cam,G.fld,{ctx:mctx,ox,oy,s,k,lineWidth:1.1,
      cellColor:i=>dist[i]<=maxD?C_HALO:null,
      sig:_pcSig+"|halo"+halo,cache:(G._dvcHalo=G._dvcHalo||{})});}

  // ---- the OTHER components, ghosted (context only; the selected event stays the subject) ----
  if(ghosts.length){
    let gc=PC.ghost;
    if(!gc){
      const P=new Path2D();let gt=0,over=false;
      for(const g of ghosts){
        const gF=g.F,gr=g.rest,nT=gF.length/3;
        if(gt+nT>200000){over=true;break;}
        gt+=nT;
        // explicit lineTo back to the start, not closePath: Chrome's Path2D.closePath is O(path length),
        // so 26k of them on one path cost ~2.4 s per orbit frame (quadratic); same segments either way
        for(let t=0;t<gF.length;t+=3){
          const a=3*gF[t],b=3*gF[t+1],c=3*gF[t+2];
          const pa=pr(gr[a],gr[a+1],gr[a+2]),pb=pr(gr[b],gr[b+1],gr[b+2]),pc=pr(gr[c],gr[c+1],gr[c+2]);
          const x0=SX(pa),y0=SY(pa);
          P.moveTo(x0,y0);P.lineTo(SX(pb),SY(pb));P.lineTo(SX(pc),SY(pc));P.lineTo(x0,y0);}}
      gc=PC.ghost={P:over?null:P};}
    if(gc.P){mctx.strokeStyle="rgba(107,120,134,.16)";mctx.lineWidth=hairline(0.5,k,v.dpr);mctx.stroke(gc.P);}
    else{ // too heavy for full wire: mark each ghost's bounds so the components at least register
      for(const g of ghosts){const b=meshBounds(g.holder,g.rest);
        const p0=pr((b.mn[0]+b.mx[0])/2,(b.mn[1]+b.mx[1])/2,(b.mn[2]+b.mx[2])/2);
        const R=0.5*Math.hypot(b.mx[0]-b.mn[0],b.mx[1]-b.mn[1],b.mx[2]-b.mn[2]);
        mctx.strokeStyle="rgba(107,120,134,.35)";mctx.lineWidth=1/k;
        mctx.beginPath();mctx.arc(SX(p0),SY(p0),s*R,0,6.29);mctx.stroke();}}}

  // ---- post-cut mesh wireframe ----
  if(showWire&&G.mesh.F.length){
    let P=PC.wire;
    if(!P){
      P=PC.wire=new Path2D();
      const F=G.mesh.F, rest=G.mesh.rest;
      for(let t=0;t<F.length;t+=3){
        const a=3*F[t],b=3*F[t+1],c=3*F[t+2];
        const pa=pr(rest[a],rest[a+1],rest[a+2]),pb=pr(rest[b],rest[b+1],rest[b+2]),pc=pr(rest[c],rest[c+1],rest[c+2]);
        const x0=SX(pa),y0=SY(pa);
        P.moveTo(x0,y0);P.lineTo(SX(pb),SY(pb));P.lineTo(SX(pc),SY(pc));P.lineTo(x0,y0);}}   // lineTo, not closePath (see ghost)
    mctx.strokeStyle=C_WIRE;mctx.lineWidth=hairline(0.6,k,v.dpr);mctx.stroke(P);}

  if(showAllCuts&&G.allQuads&&G.allQuads.length)
    drawVoxels(v,cam,G.allFld,{ctx:mctx,ox,oy,s,k,cells:false,cuts:true,
      cutFill:C_ALLCUT_FILL,cutStroke:C_ALLCUT_LINE,cutWidth:0.8});
  if((showAllCuts||showMembrane)&&G.grownQuads&&G.grownQuads.length)
    drawVoxels(v,cam,G.grownFld,{ctx:mctx,ox,oy,s,k,cells:false,cuts:true,
      cutFill:"rgba(39,200,216,.18)",cutStroke:"rgba(39,200,216,.85)",cutWidth:0.9});
  const seam=ev.tag==="seam";
  if(showMembrane&&G.memQuads&&G.memQuads.length)
    drawVoxels(v,cam,G.memFld,{ctx:mctx,ox,oy,s,k,cells:false,cuts:true,
      cutFill:seam?C_SEAM_FILL:C_GENUS_FILL,cutStroke:seam?C_SEAM_LINE:C_GENUS_LINE,cutWidth:1.2});

  // ---- the tear arc: the mesh edges the cut actually tore ----
  if(showArc&&G.arc.length){
    let P=PC.arc;
    if(!P){
      P=PC.arc=new Path2D();
      const A=G.arc, rest=G.mesh.rest;
      for(let i=0;i<A.length;i+=2){
        const a=3*A[i],b=3*A[i+1];
        const pa=pr(rest[a],rest[a+1],rest[a+2]),pb=pr(rest[b],rest[b+1],rest[b+2]);
        P.moveTo(SX(pa),SY(pa));P.lineTo(SX(pb),SY(pb));}}
    mctx.strokeStyle=C_ARC_HALO;mctx.lineWidth=4/k;mctx.stroke(P);
    mctx.strokeStyle=C_ARC;mctx.lineWidth=2/k;mctx.stroke(P);}

  // ---- the 1-COMPLEX: segments (knife material) + boundary arcs (structure), generators on top ----
  if(showComplex&&CX){
    let cx=(PC.cxFor===CX)?PC.cx:null;
    if(!cx){
      const N=CX.nodes;
      const pairsPath=arr=>{const P=new Path2D();
        for(let i=0;i<arr.length;i+=2){
          const a=3*arr[i],b=3*arr[i+1];
          const pa=pr(N[a],N[a+1],N[a+2]),pb=pr(N[b],N[b+1],N[b+2]);
          P.moveTo(SX(pa),SY(pa));P.lineTo(SX(pb),SY(pb));}
        return P;};
      const gens=[];
      for(let gi=0;gi<CX.gens.length;gi++){
        const gen=CX.gens[gi], eds=gen.edges||[];
        if(!eds.length)continue;
        const P=new Path2D();
        for(const ei of eds){
          const a=3*CX.segs[2*ei],b=3*CX.segs[2*ei+1];
          const pa=pr(N[a],N[a+1],N[a+2]),pb=pr(N[b],N[b+1],N[b+2]);
          P.moveTo(SX(pa),SY(pa));P.lineTo(SX(pb),SY(pb));}
        // handle generators: one PAL color each; non-cuttable (arc-contaminated) classes dashed
        gens.push({P,cuttable:!!gen.cuttable,color:PAL[(gi+1)%PAL.length]});}
      cx=PC.cx={segs:CX.segs.length?pairsPath(CX.segs):null,
                arcs:CX.arcs.length?pairsPath(CX.arcs):null,gens};
      PC.cxFor=CX;}
    if(cx.segs){mctx.strokeStyle="rgba(95,205,255,.40)";mctx.lineWidth=hairline(0.7,k,v.dpr);mctx.stroke(cx.segs);}
    if(cx.arcs){mctx.strokeStyle="rgba(120,220,140,.55)";mctx.lineWidth=hairline(0.9,k,v.dpr);mctx.stroke(cx.arcs);}
    if(showGens)for(const g of cx.gens){
      mctx.strokeStyle="rgba(0,0,0,.6)";mctx.lineWidth=3.6/k;mctx.stroke(g.P);
      if(!g.cuttable)mctx.setLineDash([5/k,3/k]);
      mctx.strokeStyle=g.color;mctx.lineWidth=1.8/k;mctx.stroke(g.P);
      mctx.setLineDash([]);}}

  // ---- THE DOF LAYER ----
  if(map){
    const R=map.render, n=map.n;
    if(showCoupled){
      let cc=PC.coupled;
      if(!cc||cc.k!==k){                          // marker radius is screen-constant: k is in the path
        const P=new Path2D(), r=1.5/k;
        for(let i=0;i<n;i++){
          if(map.isSplit[i]||map.groupOf[i]<0)continue;
          const p=pr(R[3*i],R[3*i+1],R[3*i+2]);
          quad(P,SX(p)-r,SY(p)-r,2*r);}
        cc=PC.coupled={k,P};}
      mctx.fillStyle=C_COUPLED;mctx.fill(cc.P);}
    if(showSplit){
      // tethers first, so the red points sit on top of their own family lines
      let T=PC.teth;
      if(!T){
        T=PC.teth=new Path2D();
        const fp=map.famPtr, fs=map.famSlots;
        for(let g=0;g+1<fp.length;g++)
          for(let i=fp[g];i<fp[g+1];i++)for(let j=i+1;j<fp[g+1];j++){
            const a=fs[i],b=fs[j];
            const pa=pr(R[3*a],R[3*a+1],R[3*a+2]),pb=pr(R[3*b],R[3*b+1],R[3*b+2]);
            T.moveTo(SX(pa),SY(pa));T.lineTo(SX(pb),SY(pb));}}
      mctx.strokeStyle=C_TETHER;mctx.lineWidth=1.1/k;mctx.stroke(T);
      let sc=PC.split;
      if(!sc||sc.k!==k){
        const P=new Path2D(), r=3/k;
        for(let i=0;i<n;i++){
          if(!map.isSplit[i])continue;
          const p=pr(R[3*i],R[3*i+1],R[3*i+2]);
          quad(P,SX(p)-r,SY(p)-r,2*r);}
        sc=PC.split={k,P};}
      mctx.fillStyle=C_SPLIT;mctx.fill(sc.P);}

    // ---- all-routes layer, colored by normalized length ----
    if(showRoutes&&routes&&routes.ev===ev){
      let m=(PC.routesFor===routes)?PC.routes:null;
      if(!m){
        m=new Map();
        const {lengths,pathPtr,pathNodes,lo,hi}=routes;
        for(let i=0;i<lengths.length;i++){
          const L=lengths[i];
          if(!isFinite(L))continue;
          const t=hi>lo?(L-lo)/(hi-lo):0;
          const st=rgb(1-0.8*t,0.25+0.45*t,0.2+0.8*t,0.85);
          let P=m.get(st);if(!P){P=new Path2D();m.set(st,P);}
          for(let q=pathPtr[i];q<pathPtr[i+1];q++){
            const sIdx=pathNodes[q], p=pr(R[3*sIdx],R[3*sIdx+1],R[3*sIdx+2]);
            if(q===pathPtr[i])P.moveTo(SX(p),SY(p));else P.lineTo(SX(p),SY(p));}}
        PC.routes=m;PC.routesFor=routes;}
      mctx.lineWidth=1.2/k;
      for(const [st,P] of m){mctx.strokeStyle=st;mctx.stroke(P);}}

    // ---- energy flow + virtual samples: the STATIC edges (dots are the animated pass) ----
    if(showVs){const vs=vsEdges(G);
      if(vs.ea.length){
        let P=(PC.vsEFor===vs)?PC.vsE:null;
        if(!P){P=edgePath(pr,SX,SY,R,vs.ea,vs.eb);PC.vsE=P;PC.vsEFor=vs;}
        mctx.strokeStyle="rgba(199,128,255,.26)";mctx.lineWidth=0.9/k;mctx.stroke(P);}}
    if(flowMode&&flow&&flow.map===G.map&&flow.ea.length){
      let m=(PC.flowEFor===flow)?PC.flowE:null;
      if(!m){m=edgePathsColored(pr,SX,SY,R,flow.ea,flow.eb,
          i=>{const t=(flow.depth[i]-1)/Math.max(1,flow.max-1);return rgb(1-0.7*t,0.85-0.55*t,0.25+0.75*t,0.32);});
        PC.flowE=m;PC.flowEFor=flow;}
      mctx.lineWidth=0.9/k;
      for(const [st,P] of m){mctx.strokeStyle=st;mctx.stroke(P);}}

    // ---- the picked route, on top of everything in the DOF layer ----
    if(route&&route.map===G.map&&pickA>=0&&pickB>=0){
      let P=(PC.routeFor===route)?PC.route:null;
      if(!P){P=new Path2D();
        for(let i=0;i<route.path.length;i++){
          const sIdx=route.path[i], p=pr(R[3*sIdx],R[3*sIdx+1],R[3*sIdx+2]);
          if(i===0)P.moveTo(SX(p),SY(p));else P.lineTo(SX(p),SY(p));}
        PC.route=P;PC.routeFor=route;}
      mctx.strokeStyle=C_PATH;mctx.lineWidth=2.4/k;mctx.stroke(P);}
    for(const [slot,col] of [[pickA,C_PICKA],[pickB,C_PICKB]]){
      if(slot<0||slot>=n)continue;
      const p=pr(R[3*slot],R[3*slot+1],R[3*slot+2]);
      mctx.strokeStyle=col;mctx.lineWidth=1.6/k;
      mctx.beginPath();mctx.arc(SX(p),SY(p),6/k,0,6.29);mctx.stroke();}}

  if(showHealth)drawHealthOverlays(v,cam,G.mesh,panel.state,{ox,oy,s,k});
  mctx.restore();

  // ---- screen-space readout ----
  mctx.font="11px ui-monospace,Menlo,Consolas,monospace";
  mctx.fillStyle="#6b7886";
  const bits=[chipLabel(ev,sel)];
  if(map){const st=map.stats;
    bits.push(NUM.format(st.slots)+" slots / "+NUM.format(st.masters)+" masters");
    bits.push(NUM.format(st.leaves)+" leaves");
    bits.push(NUM.format(st.edges)+" couplings");
    bits.push(NUM.format(st.splitFamilies)+" split families");
    if(st.keyConflicts)bits.push(st.keyConflicts+" corner-key conflicts");
    if(!G.rootConsistent)bits.push("LEAF BOXES DISAGREE ON ROOT WIDTH");}
  bits.push((ev.membrane?ev.membrane.length:0)+" membrane faces");
  if(G.grownQuads&&G.grownQuads.length)bits.push((G.grownQuads.length/12|0)+" collar faces");
  bits.push((ev.arc?ev.arc.length:0)+" tear edges");
  if(showComplex&&CX){const C=CX.ev;
    const g=CX.gens.length, cut=CX.gens.filter(x=>x.cuttable).length;
    bits.push("1-complex "+NUM.format(CX.nodes.length/3)+"N/"+NUM.format(CX.segs.length/2)+"S"
      +" · AUDIT-1 "+(C.audit1?"OK":"FAIL (chi "+C.chi_fine+" vs "+C.chi_mesh+")")
      +(C.nondisk?" · "+C.nondisk+" non-disk region"+(C.nondisk===1?"":"s"):"")
      +" · "+g+" generator"+(g===1?"":"s")+(g?" ("+cut+" cuttable)":""));}
  mctx.fillText(bits.join(MID),12,v.h-26);
  mctx.fillText("[m] wire  [a] arc  [v] membrane  [g] leaves  [x] complex  [z] generators  [d] DOFs  [r] routes  [f] flow  [n] next pair  [h] health  [c] clear",
    12,v.h-10);
}

export const mode={
  id:"genus", label:"genus",
  icon:`<svg viewBox="0 0 24 24"><ellipse cx="12" cy="12" rx="9" ry="6"/><ellipse cx="12" cy="12" rx="3.4" ry="2"/>
        <path d="M4.6 9.2c1.6 2 4.3 3.2 7.4 3.2s5.8-1.2 7.4-3.2"/></svg>`,
  chrome:{ribbon:false,transport:false,right:false,inset:false,legend:false,panel:null},
  avail:m=>m.genuscuts.length>0,
  _active:false,

  enter(){
    mode._active=true;
    ensureUI().el.style.display="block";
    ensurePanel().show(showHealth);
    buildChips();syncUI();syncAnim();
    if(!drawSpectrum)import("../components/hist.js")
      .then(h=>{drawSpectrum=h.drawSpectrum;syncUI();schedule();})
      .catch(err=>{console.warn("hist.js unavailable; route histogram disabled",err&&err.message);});
  },
  exit(){
    mode._active=false;
    if(ui)ui.el.style.display="none";
    if(chipsEl)chipsEl.style.display="none";
    if(panel)panel.show(false);
    if(raf){cancelAnimationFrame(raf);raf=0;}
    stopRoutes();
  },

  draw(v){
    const mctx=v.mctx;
    const evs=M.genuscuts;
    if(!evs.length){
      v.clear();
      if(v.glctx)resizeAndClear(v.glctx,v.w*v.dpr,v.h*v.dpr);
      centerLabel(mctx,"waiting for a genuscut event",v.w,v.h);return;}
    const before=sel;
    syncSel(evs);
    ensureUI();
    if(before!==sel||chipsEl.childElementCount!==evs.length)buildChips();
    const ev=evs[sel], G=prep(ev);
    const map=G.map;

    ensurePanel().setMesh(G.mesh,chipLabel(ev,sel));
    panel.show(showHealth);

    const ghosts=showOthers?ghostMeshes():[];
    const fb=fitWith(G,ghosts);
    cam.setPivot(fb.c);
    const f=fitView([-fb.R,-fb.R,fb.R,fb.R],v.w,v.h,34,0);
    _scr={ox:f.ox,oy:f.oy,s:f.s};      // the mapping picks must hit-test against (ghosts change the fit)
    const k=view.k, ox=f.ox, oy=f.oy, s=f.s;
    const pr=cam.project;
    const SX=p=>ox+s*p[0], SY=p=>oy-s*p[1];

    const sig=sel+"|"+cam.rot[0]+","+cam.rot[1]+"|"+fb.c[0]+","+fb.c[1]+","+fb.c[2]
      +"|"+ox+","+oy+","+s+"|"+ghosts.length+"|"+M.charts.length;
    const PC=pathCache(sig);
    const CX=showComplex?complexFor(G):null;

    const bmpSig=sig+"##"+[view.x,view.y,view.k,v.w,v.h,v.dpr,
      showWire,showOthers,showArc,showMembrane,showAllCuts,showLeaves,showComplex,showGens,
      showCoupled,showSplit,showVs,showRoutes,showHealth,flowMode,halo,
      _rev,pickA,pickB,M.complexes.length,evs.length].join("|");
    if(wantAnim()&&_bmp&&_bmpSig===bmpSig){
      v.clear();
      mctx.save();mctx.setTransform(1,0,0,1,0,0);mctx.drawImage(_bmp,0,0);mctx.restore();
    }else{
      drawStatic(v,{ev,G,map,ghosts,CX,PC,k,ox,oy,s,pr,SX,SY});
      if(wantAnim()){snapStatic(v.mesh);_bmpSig=bmpSig;}
      else _bmpSig="";
    }

    // ---- animated overlay: particles streaming along the already-drawn coupling edges ----
    if(map){
      const R=map.render;
      mctx.save();
      mctx.translate(view.x,view.y);mctx.scale(k,k);
      if(showVs){const vs=vsEdges(G);
        if(vs.ea.length)drawEdgeDots(mctx,pr,SX,SY,R,vs.ea,vs.eb,vs.phase,k,"rgba(199,128,255,.85)");}
      if(flowMode&&flow&&flow.map===G.map&&flow.ea.length)
        drawEdgeDots(mctx,pr,SX,SY,R,flow.ea,flow.eb,flow.phase,k,"rgba(255,238,120,.92)");
      mctx.restore();}
    syncAnim();          // the RAF loop lives and dies with what is actually animating on screen
  },

  // ---- input: drag = orbit, a short still click = pick ----
  onPointer(type,e,v){
    if(type==="down"){
      drag={x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,
            t0:(typeof performance!=="undefined"?performance.now():Date.now()),
            pan:e.button===1||e.shiftKey,moved:false};
      try{v.mesh.setPointerCapture(e.pointerId);}catch(_){}}
    else if(type==="move"){
      if(!drag)return;
      const dx=e.clientX-drag.x, dy=e.clientY-drag.y;
      drag.x=e.clientX;drag.y=e.clientY;
      if(Math.hypot(e.clientX-drag.x0,e.clientY-drag.y0)>4)drag.moved=true;
      if(drag.pan){view.x+=dx;view.y+=dy;}else cam.orbit(dx,dy);
      schedule();}
    else if(type==="up"||type==="cancel"){
      const d=drag;drag=null;
      if(type!=="up"||!d)return;
      const dt=(typeof performance!=="undefined"?performance.now():Date.now())-d.t0;
      if(d.moved||dt>250)return;                                 // that was an orbit, not a pick
      if(Math.hypot(e.clientX-d.x0,e.clientY-d.y0)>4)return;
      pickAt(e,v);}
    else if(type==="dblclick"){cam.rot[0]=0.5;cam.rot[1]=0.6;view.k=1;view.x=0;view.y=0;schedule();}
  },
  onWheel(e,v){e.preventDefault();applyWheelZoom(view,e,v.mesh.getBoundingClientRect());schedule();},
  onKey(e){
    const c=e.key.toLowerCase();
    const G=cur();
    if(c==="m")showWire=!showWire;
    else if(c==="o")showOthers=!showOthers;
    else if(c==="a")showArc=!showArc;
    else if(c==="v")showMembrane=!showMembrane;
    else if(c==="g")showLeaves=!showLeaves;
    else if(c==="x")showComplex=!showComplex;
    else if(c==="z")showGens=!showGens;
    else if(c==="d"){showCoupled=!showCoupled;showSplit=showCoupled;}
    else if(c==="r"){showRoutes=!showRoutes;
      if(showRoutes){if(G&&(!routes||routes.ev!==G.ev))startRoutes(G);}else stopRoutes();}
    else if(c==="f"){flowMode=!flowMode;if(!flowMode)flow=null;syncAnim();}
    else if(c==="n"){if(G)nextSplitPair(G);}
    else if(c==="h"){showHealth=!showHealth;if(panel)panel.show(showHealth);}
    else if(c==="c"){pickA=pickB=-1;route=null;flow=null;pairIdx=-1;_rev++;
      routeMsg="click two DOFs to route the coupling path";syncAnim();}
    else if(c==="["){selectEvent(sel-1);return;}
    else if(c==="]"){selectEvent(sel+1);return;}
    else return;
    syncUI();schedule();}
};

const PICK_PX=14;
function pickAt(e,v){
  const G=cur();
  if(!G||!G.map||!_scr)return;
  const map=G.map, R=map.render;
  const f=_scr, k=view.k, pr=cam.project;
  const toScreen=(x,y,z)=>{const p=pr(x,y,z);
    return [view.x+k*(f.ox+f.s*p[0]), view.y+k*(f.oy-f.s*p[1])];};
  const rect=v.mesh.getBoundingClientRect();
  const mx=e.clientX-rect.left, my=e.clientY-rect.top;
  let best=-1, bestD=PICK_PX;
  for(let i=0;i<map.n;i++){
    if(map.groupOf[i]<0)continue;                              // slot no leaf references: not on screen
    const q=toScreen(R[3*i],R[3*i+1],R[3*i+2]);
    const d=Math.hypot(q[0]-mx,q[1]-my);
    if(d<bestD){bestD=d;best=i;}}
  if(best<0){pickComponentAt(mx,my,toScreen);return;}          // missed the DOF layer: component select
  if(flowMode){runFlow(G,best);syncUI();schedule();return;}
  if(pickA>=0&&pickB>=0){pickA=pickB=-1;route=null;}
  if(pickA<0){pickA=best;routeMsg="A = slot "+pickA+" -- pick B";}
  else{
    if(best===pickA){const g=map.groupOf[best];
      if(g>=0){const from=map.groupPtr[g], to=map.groupPtr[g+1];
        for(let t=from;t<to;t++)if(map.groupSlots[t]!==pickA){best=map.groupSlots[t];break;}}}
    pickB=best;routeNow(G);}
  syncUI();schedule();}

function pickComponentAt(mx,my,toScreen){
  const ghosts=showOthers?ghostMeshes():[];
  if(!ghosts.length)return;
  const hit=pickMeshAt(ghosts,mx,my,toScreen,14);
  if(!hit)return;
  const it=hit.item;
  if(it.ev!=null){selectEvent(it.ev);return;}
  const b=meshBounds(it.holder,it.rest);
  const bc=[(b.mn[0]+b.mx[0])/2,(b.mn[1]+b.mx[1])/2,(b.mn[2]+b.mx[2])/2];
  const bR=Math.max(0.5*Math.hypot(b.mx[0]-b.mn[0],b.mx[1]-b.mn[1],b.mx[2]-b.mn[2]),1e-9);
  const evs=M.genuscuts;
  let bestEv=-1, bestD=1e30;
  for(let j=0;j<evs.length;j++){
    const g=prep(evs[j]);
    if(!g.mesh.rest.length)continue;
    const gb=meshBounds(g,g.mesh.rest);
    const d=Math.hypot((gb.mn[0]+gb.mx[0])/2-bc[0],(gb.mn[1]+gb.mx[1])/2-bc[1],(gb.mn[2]+gb.mx[2])/2-bc[2]);
    if(d<bestD){bestD=d;bestEv=j;}}
  if(bestEv>=0&&bestD<=bR){selectEvent(bestEv);return;}
  routeMsg="chart "+(it.ci!=null?it.ci:"?")+" has no cut events (clean disk)";
  syncUI();schedule();}

function edgePath(pr,SX,SY,R,ea,eb){
  const P=new Path2D();
  for(let i=0;i<ea.length;i++){
    const a=ea[i],b=eb[i];
    const pa=pr(R[3*a],R[3*a+1],R[3*a+2]),pb=pr(R[3*b],R[3*b+1],R[3*b+2]);
    P.moveTo(SX(pa),SY(pa));P.lineTo(SX(pb),SY(pb));}
  return P;}
function edgePathsColored(pr,SX,SY,R,ea,eb,colorAt){
  const m=new Map();
  for(let i=0;i<ea.length;i++){
    const a=ea[i],b=eb[i], st=colorAt(i);
    let P=m.get(st);if(!P){P=new Path2D();m.set(st,P);}
    const pa=pr(R[3*a],R[3*a+1],R[3*a+2]),pb=pr(R[3*b],R[3*b+1],R[3*b+2]);
    P.moveTo(SX(pa),SY(pa));P.lineTo(SX(pb),SY(pb));}
  return m;}
function drawEdgeDots(ctx,pr,SX,SY,R,ea,eb,phase,k,dotCss){
  const n=ea.length;
  if(!n)return;
  const dots=new Path2D(), r=1.9/k;
  for(let i=0;i<n;i++){
    const a=ea[i],b=eb[i];
    const s=(animT*0.45+phase[i])%1;                    // authority -> consumer, ~0.45 cycles/s
    const x=R[3*a]+s*(R[3*b]-R[3*a]), y=R[3*a+1]+s*(R[3*b+1]-R[3*a+1]), z=R[3*a+2]+s*(R[3*b+2]-R[3*a+2]);
    const p=pr(x,y,z);
    quad(dots,SX(p)-r,SY(p)-r,2*r);}
  ctx.fillStyle=dotCss;ctx.fill(dots);}
// Filled square as an explicit 4-line subpath. Path2D.rect (like closePath) is O(path length) per call in
// Chrome -- 11k rects 32 ms, 40k rects 2.4 s -- while lineTo is O(1); fill closes the subpath, same pixels.
function quad(P,x,y,w){P.moveTo(x,y);P.lineTo(x+w,y);P.lineTo(x+w,y+w);P.lineTo(x,y+w);P.lineTo(x,y);}

function rgb(r,g,b,a){
  return "rgba("+Math.round(255*Math.max(0,Math.min(1,r)))+","+Math.round(255*Math.max(0,Math.min(1,g)))+
         ","+Math.round(255*Math.max(0,Math.min(1,b)))+","+a+")";}

export default mode;
