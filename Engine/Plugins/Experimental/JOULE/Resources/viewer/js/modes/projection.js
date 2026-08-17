"use strict";
import {M, curFrames, loadFrameBin, schedule} from "../model.js";
import {makeCamera, makeView, distPtSeg} from "../core/math.js";
import {resizeAndClear} from "../core/gl.js";
import {PM_NAME, PM_COL, sdfColor, chartCol, chartRGB, turbo, hash01} from "../core/ramps.js";
import {drawArrow2D, drawGizmo, marker, reticle, strokeBox, boxCorners} from "../core/draw2d.js";
import {drawSpectrum} from "../components/hist.js";
import {UI} from "../components/colorsrc.js";
import {cfg, decodeProj, closestUV, cellBoxOf, sdfEval, decompose,
        gateReadPoint, readAtField, sampleMetric} from "./projfield.js";

const $=s=>document.querySelector(s);
const wire=(sel,ev,fn)=>{const el=$(sel);if(el)el[ev]=fn;};   // the panel markup is optional; never throw at boot

const cam=makeCamera(.5,.6);                 // independent camera (pitch,yaw) for the project 3D pane
let pview=[makeView(),makeView()];           // per-pane zoom+pan: [0]=3D left, [1]=UV right
let projFocus=null;                          // {pivot:[x,y,z], radius} -- re-centres + fits the 3D pane
let projOffset=0;                            // normal offset slider, -100..100 -> +-3 voxel-widths
let probe=null;                              // {rc, Q:[x,y,z]} (absolute world query; srcT derived per draw)
let probeArmed=false;                        // armed: the NEXT 3D-view click drops the probe
let selSample=null;                          // clicked bulk sample {ci, id} -- highlighted
let scatterMode="surface";                   // surface | grid | jitter | random | none
let sampDraw="both";                         // bulk sample rendering: both | points | lines | off
let sdfVis="off";                            // SDF overlay: off | scalar | vec | both
let cellVis=false;                           // cells as method-colored cubes
let filledGeo=false;                         // shaded solid triangles (depth-sorted) vs wireframe
let focusArm=false;                          // armed: next 3D drag is a box-select to re-pivot/zoom
let projSelRect=null;                        // {x0,y0,x1,y1} live rubber-band (CSS px, canvas-relative)
let rTab="timeline";                         // right-column tab: timeline | error | memory
let projHistData=null, projOffData=null;     // {vals,metric,max} for the two spectrum charts
let _pv=null;                                // last draw's view transform (probe/gizmo hit-testing)
let pdrag=null;                              // active pointer drag
let active=false;                            // this mode is the one on screen (drives the tab chrome)
let projAnim=false, projAmp=100, projFreq=0.3, _projRAF=null, _projT0=0;   // cosine offset animation

function ensureProjDecoded(){
  for(const key in M.atlasCharts){ const a=M.atlasCharts[key], P=a&&a.proj;
    if(!P||P._bs===2||!P.raw)continue;
    try{ decodeProj(P,P.raw); P._bs=2; }
    catch(err){ P._bs=0; P.raw=null; console.error("projassets decode failed",key,err); } }
}

function setRTab(name){ rTab=name; const on=active;
  const tabs=$("#rtabs"); if(tabs)tabs.style.display=on?"flex":"none";
  const showErr=on&&name==="error", showMem=on&&name==="memory", showTL=!on||name==="timeline";
  const set=(id,v)=>{const el=$(id);if(el)el.style.display=v?"":"none";};
  set("#rtimeline",showTL); set("#rhist",showErr); set("#rmem",showMem);
  const tog=(id,v)=>{const b=$(id);if(b)b.classList.toggle("on",v);};
  tog("#tabTL",showTL); tog("#tabERR",showErr); tog("#tabMEM",showMem);
  if(showErr)drawProjHists(); if(showMem)renderMem(); }
function drawProjHists(){ drawSpectrum("histc","histlbl",projHistData); drawSpectrum("histoff","histofflbl",projOffData); }

// ---- memory breakdown: the projection field's runtime footprint (what you'd actually store/ship) ----
function fmtB(b){ return b<1024?b+" B":b<1048576?(b/1024).toFixed(1)+" KiB":(b/1048576).toFixed(2)+" MiB"; }
const _memCache=new WeakMap();   // P -> static field-size breakdown (assets are immutable once decoded)
function chartMem(P){ let m=_memCache.get(P); if(m)return m;
  let tril=P.Uprime.length*4, vtilde=P.Vtilde.length*4, sdf=0,prim=0,hdr=0,menu=0,sdfCells=0,sdfCorners=0;
  P.cells.forEach(cell=>{
    hdr+=1;                                                   // chosen method id (1 byte in a packed runtime)
    const cp=cell.menuParams[cell.method]||[];
    if(cell.method===2){ sdf+=cp.length*4; sdfCells++; sdfCorners+=(cp.length>=3?cp[0]*cp[1]*cp[2]:0); }
    else prim+=cp.length*4;                                   // planar/skeleton/curvfit floats (identity = 0)
    let mm=5*4+2*4; for(let k=0;k<5;k++)mm+=(cell.menuParams[k]||[]).length*4;   // full debug menu wire
    menu+=mm; });
  m={tril,vtilde,sdf,prim,hdr,menu,cells:P.cells.size,sdfCells,sdfCorners,ndof:P.Uprime.length/2};
  _memCache.set(P,m); return m; }
function renderMem(){ const el=$("#rmem"); if(!el)return;
  const charts=[]; for(const key in M.atlasCharts){const a=M.atlasCharts[key]; if(a&&a.proj&&a.proj._bs===2)charts.push(a);}
  if(!charts.length){ el.innerHTML='<h2>memory</h2><div class="memlbl">projection assets not loaded yet</div>'; return; }
  let tril=0,sdf=0,prim=0,hdr=0,menu=0,vtilde=0,cells=0,sdfCells=0,sdfCorners=0,ndof=0,newt=0,newtRes2=0;
  for(const a of charts){ const m=chartMem(a.proj);
    tril+=m.tril;sdf+=m.sdf;prim+=m.prim;hdr+=m.hdr;menu+=m.menu;vtilde+=m.vtilde;cells+=m.cells;sdfCells+=m.sdfCells;sdfCorners+=m.sdfCorners;ndof+=m.ndof;
    const T=a.surfTex; if(T){newt+=T.res*T.res*25; newtRes2=T.res;} }   // newton atlas: 3 float N + 3 float P + 1 byte cov / texel
  const field=tril+sdf+prim+hdr, barMax=Math.max(tril,sdf,prim,hdr,menu,vtilde,newt,1);
  const row=(lbl,b,col)=>`<div class="memrow"><span>${lbl}</span><span class="memv">${fmtB(b)} · ${(100*b/field).toFixed(0)}%</span><div class="membar"><i style="width:${(100*b/barMax).toFixed(1)}%;background:${col}"></i></div></div>`;
  const tot=(lbl,b)=>`<div class="memrow tot"><span>${lbl}</span><span class="memv">${fmtB(b)}</span><div class="membar"></div></div>`;
  el.innerHTML=`<h2>memory · projection field</h2>`+
    `<div class="memlbl">${charts.length} chart${charts.length>1?"s":""} · ${cells.toLocaleString()} cells · ${ndof.toLocaleString()} field DOFs · ${(field/Math.max(1,cells)).toFixed(1)} B/cell</div>`+
    row("trilinear U' (field)",tril,"#5aa5e0")+
    row("SDF inline φ",sdf,"#e0a63c")+
    row("cell primitives",prim,"#3ce0a6")+
    row("cell headers (ids)",hdr,"#8a8f98")+
    tot("field total (shippable)",field)+
    `<div class="memlbl">SDF: ${sdfCells.toLocaleString()} cells (${cells?(100*sdfCells/cells).toFixed(0):0}% of cells) · ${sdfCorners.toLocaleString()} φ samples · ${sdfCells?(sdfCorners/sdfCells).toFixed(1):0} corners/cell avg</div>`+
    `<h2 style="margin-top:14px">debug / viewer-only</h2>`+
    row("full menu (5 methods + scores)",menu,"#c060e0")+
    row("Vtilde (ground-truth UV)",vtilde,"#6b7886")+
    (newt?row(`newton atlas (baked @${newtRes2})`,newt,"#ff3ec8"):"")+
    tot("grand total (in-viewer)",tril+vtilde+menu+newt); }

function drawProbe3D(ctx,PB,p3,X3,Y3,k0){ const {Q,dc}=PB;
  const qs=p3(Q[0],Q[1],Q[2]),fs=p3(dc.foot[0],dc.foot[1],dc.foot[2]);
  for(let m=0;m<5;m++){const pm=dc.per[m];if(!pm)continue;const ls=p3(pm.qp[0],pm.qp[1],pm.qp[2]);
    ctx.strokeStyle=PM_COL[m]+"aa";ctx.lineWidth=(m===dc.chosen?1.4:.7)/k0;ctx.beginPath();ctx.moveTo(X3(qs),Y3(qs));ctx.lineTo(X3(ls),Y3(ls));ctx.stroke();
    marker(ctx,X3(ls),Y3(ls),(m===dc.chosen?2.6:1.8),PM_COL[m],k0);}
  if(dc.refined){const cs=p3(dc.per[dc.chosen]?dc.per[dc.chosen].qp[0]:dc.foot[0],dc.per[dc.chosen]?dc.per[dc.chosen].qp[1]:dc.foot[1],dc.per[dc.chosen]?dc.per[dc.chosen].qp[2]:dc.foot[2]);
    const rs=p3(dc.refined.q[0],dc.refined.q[1],dc.refined.q[2]);      // Newton-refined landing (magenta) from the chosen point
    ctx.strokeStyle="#ff3ec8";ctx.lineWidth=1.4/k0;ctx.beginPath();ctx.moveTo(X3(cs),Y3(cs));ctx.lineTo(X3(rs),Y3(rs));ctx.stroke();
    marker(ctx,X3(rs),Y3(rs),2.8,"#ff3ec8",k0);}
  reticle(ctx,X3(fs),Y3(fs),3.2,"#eef2f7",k0,1.2);                    // true foot
  marker(ctx,X3(qs),Y3(qs),3,"#ffffff",k0);                           // query Q ...
  ctx.strokeStyle="#0b0e12";ctx.lineWidth=.6/k0;ctx.stroke(); }       // ... re-stroked dark so it reads on white geo
function drawProbeUV(ctx,PB,XU,YU,k1){ const {dc,rc}=PB,toA=rc.toA; if(!toA)return; const tu=toA(dc.uvT);
  for(let m=0;m<5;m++){const pm=dc.per[m];if(!pm)continue;const pu=toA(pm.uv);
    ctx.strokeStyle=PM_COL[m]+"88";ctx.lineWidth=.6/k1;ctx.beginPath();ctx.moveTo(XU(tu),YU(tu));ctx.lineTo(XU(pu),YU(pu));ctx.stroke();
    marker(ctx,XU(pu),YU(pu),(m===dc.chosen?2.6:1.8),PM_COL[m],k1);}
  if(dc.refined){const ru=toA(dc.refined.uv);marker(ctx,XU(ru),YU(ru),2.4,"#ff3ec8",k1);}   // Newton-refined read
  marker(ctx,XU(tu),YU(tu),2.4,"#5aaae1",k1); }                                             // uv_true
function inspectorHTML(dc){ const nm=PM_NAME,f=x=>x.toFixed(3);
  const sp=dc.cell.menuParams[2],sdfShape=(sp&&sp.length>=4)?`${sp[0]|0}×${sp[1]|0}×${sp[2]|0}`:null;   // inline sdf micro-grid
  const menu=[0,1,2,3,4].map(m=>{const p=dc.per[m];const on=(m===dc.chosen);const bst=(m===dc.bestM);
    const tag=(m===2&&sdfShape)?` <span style="color:${UI.muted}">[${sdfShape}]</span>`:"";
    return `<span style="color:${PM_COL[m]}">${nm[m]}</span> ${p?f(p.err):"—"}${on?"◄":bst?"★":""}${tag}`;}).join(" · ");
  const ij=dc.cellIjk;
  let s=`<b>cell (${ij[0]},${ij[1]},${ij[2]})</b> → <b style="color:${PM_COL[dc.chosen]}">${nm[dc.chosen]}</b><br>`;
  s+=`<b>E_total ${f(dc.E_total)}</b> = field ${f(dc.E_field)} + proj ${f(dc.E_proj)} <span style="color:${UI.muted}">(geom ${f(dc.geom)})</span><br>`;
  s+=`chosen <b style="color:${PM_COL[dc.chosen]}">${nm[dc.chosen]}</b> · best <span style="color:${PM_COL[dc.bestM]}">${nm[dc.bestM]}</span> · sel_gap ${f(dc.E_sel_gap)}<br>`;
  s+=`field  U ${f(dc.dU)} · U' ${f(dc.E_total)} · ΔU'gain ${(dc.dFit>=0?"+":"")}${f(dc.dFit)}<br>`;
  s+=`menu ${menu}`;
  if(dc.sdf!=null)s+=`<br><span style="color:${UI.muted}">φ(Q) ${dc.sdf>=0?"+":""}${f(dc.sdf)}</span>`;
  if(dc.refined)s+=`<br><span style="color:#ff3ec8">newton</span> E ${f(dc.refined.err)} <span style="color:${UI.muted}">(was ${f(dc.E_total)})</span> · geom ${f(dc.refined.geom)}`;
  return s; }

function gizmoL(){ return probe&&probe.rc&&probe.rc.proj?2.0/(probe.rc.proj.s||1):1.0; }   // 2 voxel widths
// the probe's OWNING cell as a method-colored cube (emphasised) -- the cell that produced `chosen`.
function drawProbeCell(ctx,PB,p3,X3,Y3,k0){ const P=PB.rc.proj,dc=PB.dc; if(!dc||!dc.cellIjk)return;
  const pm=P.cellPmin,cw=1/P.cellS,[i,j,k]=dc.cellIjk,col=PM_COL[dc.chosen]||"#888";
  strokeBox(ctx,boxCorners([pm[0]+i*cw,pm[1]+j*cw,pm[2]+k*cw],cw,p3,X3,Y3),col,k0,2); }
// projection field: draw each baked cell (on the DECOUPLED cell grid) as a wireframe cube colored by method.
function drawCellMethods(ctx,rc,p3,X3,Y3,k0){ const P=rc.proj; if(!P||P._bs!==2||!P.cells)return;
  const pm=P.cellPmin,cw=1/P.cellS,ny=P.cellN[1],nz=P.cellN[2];
  P.cells.forEach((cell,vf)=>{ const k=vf%nz,t=(vf/nz)|0,j=t%ny,i=(t/ny)|0,col=PM_COL[cell.method]||"#888";
    const o=[pm[0]+i*cw,pm[1]+j*cw,pm[2]+k*cw];
    strokeBox(ctx,boxCorners(o,cw,p3,X3,Y3),col+"99",k0,1);
    const cs=p3(o[0]+0.5*cw,o[1]+0.5*cw,o[2]+0.5*cw);                                 // center dot (method color)
    marker(ctx,X3(cs),Y3(cs),1.6,col,k0); }); }
function drawSdfField(ctx,rc,p3,X3,Y3,k0,mode){ const P=rc.proj; if(!P||P._bs!==2||!P.cells)return;
  const vw=1/P.s,doS=(mode==="scalar"||mode==="both"),doV=(mode==="vec"||mode==="both");
  P.cells.forEach((cell,vf)=>{ const p=cell.menuParams[2]; if(!p||p.length<4)return;   // only cells with an inline sdf grid
    const cb=cellBoxOf(P,vf),o=cb.o,cw=cb.cw,cx=p[0]|0,cy=p[1]|0,cz=p[2]|0,ni=[Math.max(1,cx-1),Math.max(1,cy-1),Math.max(1,cz-1)];
    for(let i=0;i<cx;i++)for(let j=0;j<cy;j++)for(let k=0;k<cz;k++){const phi=p[3+((i*cy+j)*cz+k)];if(!isFinite(phi))continue;
      const w=[o[0]+(cx>1?i/ni[0]:0)*cw,o[1]+(cy>1?j/ni[1]:0)*cw,o[2]+(cz>1?k/ni[2]:0)*cw],ps=p3(w[0],w[1],w[2]),col=sdfColor(phi,vw);
      if(doV){const r=sdfEval(o,cw,p,w);if(r){const gn=Math.hypot(r.grad[0],r.grad[1],r.grad[2])||1;
        const e=[w[0]-phi*r.grad[0]/gn,w[1]-phi*r.grad[1]/gn,w[2]-phi*r.grad[2]/gn],es=p3(e[0],e[1],e[2]);  // P - φ·∇φ̂
        drawArrow2D(ctx,X3(ps),Y3(ps),X3(es),Y3(es),k0,col);}}
      if(doS)marker(ctx,X3(ps),Y3(ps),(doV?1.0:1.8),col,k0);} }); }

function scatterPoints(rc,isMain,hz,offW){
  if(scatterMode==="none")return [];                                   // probe-only: no bulk sample set
  const F=rc.topo.F,rest=rc.topo.rest,nrm=rc.fld.nrm,nT=F.length/3,pts=[];
  if(scatterMode==="surface"){
    const stepN=Math.max(1,Math.ceil(nT/(isMain?3500:1000)));
    for(let t=0;t<nT;t+=stepN){ if(isMain&&hz&&hz[t]>=0)continue;
      const A=F[3*t],B=F[3*t+1],Cc=F[3*t+2];
      const C=[(rest[3*A]+rest[3*B]+rest[3*Cc])/3,(rest[3*A+1]+rest[3*B+1]+rest[3*Cc+1])/3,(rest[3*A+2]+rest[3*B+2]+rest[3*Cc+2])/3];
      pts.push({P:[C[0]+offW*nrm[3*t],C[1]+offW*nrm[3*t+1],C[2]+offW*nrm[3*t+2]],C,t,id:t}); }
    return pts; }
  let mn,ex; const P=rc.proj;
  if(P&&P._bs===2&&P.cellPmin){ const cw=1/P.cellS; mn=P.cellPmin.slice(); ex=[P.cellN[0]*cw,P.cellN[1]*cw,P.cellN[2]*cw]; }
  else{ mn=[1e30,1e30,1e30]; let mx=[-1e30,-1e30,-1e30];
    for(let i=0;i<rest.length;i+=3)for(let d=0;d<3;d++){const v=rest[i+d];if(v<mn[d])mn[d]=v;if(v>mx[d])mx[d]=v;}
    ex=[mx[0]-mn[0],mx[1]-mn[1],mx[2]-mn[2]]; }
  const T=isMain?3500:1000,seed=rc.ci*99173+1;
  if(scatterMode==="random"){
    for(let id=0;id<T;id++)pts.push({P:[mn[0]+hash01(seed+id*3)*ex[0],mn[1]+hash01(seed+id*3+1)*ex[1],mn[2]+hash01(seed+id*3+2)*ex[2]],C:null,t:null,id});
    return pts; }
  const gm=Math.cbrt(Math.max(1e-12,ex[0]*ex[1]*ex[2])),base=Math.cbrt(T),   // per-axis counts ∝ AABB extents
    nd=[Math.max(2,Math.round(base*(ex[0]/gm))),Math.max(2,Math.round(base*(ex[1]/gm))),Math.max(2,Math.round(base*(ex[2]/gm)))];
  const jit=scatterMode==="jitter"; let id=0;
  for(let i=0;i<nd[0];i++)for(let j=0;j<nd[1];j++)for(let k=0;k<nd[2];k++){
    const fx=(i+(jit?hash01(seed+id*3):0.5))/nd[0],fy=(j+(jit?hash01(seed+id*3+1):0.5))/nd[1],fz=(k+(jit?hash01(seed+id*3+2):0.5))/nd[2];
    pts.push({P:[mn[0]+fx*ex[0],mn[1]+fy*ex[1],mn[2]+fz*ex[2]],C:null,t:null,id:id++}); }
  return pts; }

function draw(v){
  const mctx=v.mctx, W=v.w, H=v.h, midX=W/2;
  v.clear();                                            // full-redraw mode: always draws something
  if(v.glctx)resizeAndClear(v.glctx,v.mesh.width,v.mesh.height);
  ensureProjDecoded();                                  // a chart's /bin can land after enter()
  const FR=curFrames(); if(M.playhead>=FR.length)M.playhead=Math.max(0,FR.length-1);
  loadFrameBin(FR[M.playhead]);                         // renderAll's lazy per-frame geometry fetch
  const msg=t=>{mctx.fillStyle=UI.muted;mctx.font="13px monospace";mctx.fillText(t,20,30);};
  const AC=M.atlasCharts;
  if(!AC||!AC[0]||!M.atlas||!M.atlas.uv){msg("loading packed atlas…");return;}
  // ready charts = those whose topo (rest+F), field operator, and corner-U bundle have all arrived
  const ready=[];
  for(const key in AC){const a=AC[key],tp=a.topo,topo=M.topo[tp],fld=M.field[tp];
    if(topo&&topo.F&&fld&&fld._bs===2&&fld.nrm&&a._bs===2&&a.U&&a.pmin) ready.push({ci:+key,a,tp,topo,fld,proj:a.proj});}
  if(!ready.length){msg("loading field operators…");return;}
  const projReady=ready.some(r=>r.proj&&r.proj._bs===2);       // debug assets (U'/SDF/cells) available?
  const useMetric=projReady&&cfg.colorBy!=="drift";
  const mainRC=ready.find(r=>r.ci===0)||ready[0];
  const XF=(M.xfer.fine&&M.xfer.fine.xform)?M.xfer.fine.xform:null;
  const toFin=(ch,q)=>(XF&&3*ch+2<XF.length)?[q[0]*XF[3*ch]+XF[3*ch+1],q[1]*XF[3*ch]+XF[3*ch+2]]:q;
  const voxW=mainRC.a.gs?1/mainRC.a.gs:1, offW=(projOffset/100)*3*voxW;   // uniform world offset (all charts share the grid scale)
  const hz=(M.hoist[0]&&M.hoist[0].hoisted)?M.hoist[0].hoisted:null;      // main-chart kept filter (hoisted faces live in islands)
  // ---- per-chart samples: centroid on-surface + offset off-surface, both projected through THAT chart's field ----
  let maxDrift=1e-12,sumDrift=0,nd=0,nsamp=0,maxMetric=1e-12,maxOff=1e-12;
  for(const rc of ready){const {ci,a}=rc;
    const toA=q=>toFin(ci,[a.s*q[0]-a.mn[0]+a.off[0], a.s*q[1]-a.mn[1]+a.off[1]]);  // chart-local UV -> atlas -> final frame
    const isMain=(ci===0);
    rc.toA=toA; rc.samp=[];
    for(const pt of scatterPoints(rc,isMain,hz,offW)){
      let {P,C,t,id}=pt;
      if(C===null){const ch=closestUV(rc,P,false);C=ch.foot;t=ch.tri;}     // AABB scatter: resolve on-surface anchor + nearest tri
      const Rp=gateReadPoint(rc,P);                                       // GATE: cell by where P lands
      const rl=readAtField(rc,C,t), pl=readAtField(rc,Rp,t); if(!rl||!pl)continue;
      const ruv=(rc.proj&&rc.proj._bs===2)?toA(closestUV(rc,P,false).uv):toA(rl);
      const puv=toA(pl),dr=Math.hypot(puv[0]-ruv[0],puv[1]-ruv[1]);
      if(dr>maxDrift)maxDrift=dr; sumDrift+=dr; nd++;
      // "how off surface am I": world distance from the READ/landing point to the true surface (0 = on surface).
      const off=(rc.proj&&rc.proj._bs===2)?(function(){const ft=closestUV(rc,Rp,false).foot;return Math.hypot(Rp[0]-ft[0],Rp[1]-ft[1],Rp[2]-ft[2]);})()/voxW:0;
      if(off>maxOff)maxOff=off;
      const sp={C,P,Rp,ruv,puv,dr,off,t,id};
      if(useMetric){const mm=sampleMetric(rc,sp); if(mm){sp.mv=mm.v;sp.mi=mm.mi;if(mm.v>maxMetric)maxMetric=mm.v;}}
      rc.samp.push(sp);}
    nsamp+=rc.samp.length;}
  const meanDrift=nd?sumDrift/nd:0;
  { const useM=useMetric&&cfg.colorBy!=="method", ev=[],ov=[]; for(const rc of ready)for(const sp of rc.samp){ev.push(useM?(sp.mv||0):sp.dr);ov.push(sp.off||0);}
    projHistData={vals:ev, metric:(cfg.colorBy==="method"?"drift":(useMetric?cfg.colorBy:"drift"))+" (uv)", max:(useMetric&&cfg.colorBy!=="method")?maxMetric:maxDrift};
    projOffData ={vals:ov, metric:"|read − surface| (vox)", max:maxOff}; }
  // color a sample dot by the active mode: categorical method, a decomposition metric, or drift.
  const sampCol=sp=>cfg.colorBy==="method"?(sp.mi!=null?PM_COL[sp.mi]:"#556"):
    useMetric?turbo(Math.min(1,(sp.mv||0)/maxMetric)):turbo(Math.min(1,sp.dr/maxDrift));
  // free probe: absolute world Q (moved by the gizmo); source tri = nearest surface tri; full decomposition.
  let PB=null;
  if(probe&&probe.rc&&probe.rc.proj&&probe.rc.proj._bs===2){ const rc=probe.rc,Q=probe.Q;
    const dc=decompose(rc,Q,true); if(dc)PB={rc,Q,dc}; }
  // resolve the clicked sample {ci,id} to the live sample in this frame (for highlighting).
  let selSp=null; if(selSample)for(const rc of ready){ if(rc.ci!==selSample.ci)continue;
    for(const sp of rc.samp)if(sp.id===selSample.id){selSp={rc,sp};break;} if(selSp)break; }
  mctx.strokeStyle="#232b35";mctx.lineWidth=1;mctx.beginPath();mctx.moveTo(midX,0);mctx.lineTo(midX,H);mctx.stroke();
  // ---- LEFT: whole 3D mesh (all charts' rest, world-consistent), tinted by chart; fit from the main chart ----
  const mrest=mainRC.topo.rest;
  let cx=0,cy=0,cz=0;                                                     // pivot = focus selection, else mesh centroid
  if(projFocus){cx=projFocus.pivot[0];cy=projFocus.pivot[1];cz=projFocus.pivot[2];}
  else{const mnv=mrest.length/3;for(let i=0;i<mrest.length;i+=3){cx+=mrest[i];cy+=mrest[i+1];cz+=mrest[i+2];}cx/=mnv;cy/=mnv;cz/=mnv;}
  cam.setPivot([cx,cy,cz]);
  const p3=cam.project;
  let S3;                                                                 // fit the focus radius, else the whole-mesh bbox
  if(projFocus){S3=Math.min(midX,H)*0.42/(projFocus.radius||1);}
  else{let mn=1e30,mx=-1e30;for(let i=0;i<mrest.length;i+=3){const p=p3(mrest[i],mrest[i+1],mrest[i+2]);if(p[0]<mn)mn=p[0];if(p[0]>mx)mx=p[0];if(p[1]<mn)mn=p[1];if(p[1]>mx)mx=p[1];}S3=Math.min(midX,H)*0.42/((mx-mn)||1);}
  const ox3=midX/2,oy3=H/2,X3=p=>ox3+S3*p[0],Y3=p=>oy3-S3*p[1];
  mctx.save();mctx.beginPath();mctx.rect(0,0,midX,H);mctx.clip();
  mctx.translate(pview[0].x,pview[0].y);mctx.scale(pview[0].k,pview[0].k);const k0=pview[0].k;
  const L=[0.33,0.5,0.8];                                                 // fixed world light dir
  for(const rc of ready){const {ci,topo}=rc; const F=topo.F,rest=topo.rest,nrm=rc.fld.nrm,nT=F.length/3,PR=new Array(rest.length/3);
    for(let i=0;i<PR.length;i++)PR[i]=p3(rest[3*i],rest[3*i+1],rest[3*i+2]); rc.PR=PR;
    if(filledGeo){                                       // shaded solid triangles (depth-sorted painter's)
      const base=chartRGB(ci),tris=[];
      for(let t=0;t<nT;t++){ if(ci===0&&hz&&hz[t]>=0)continue; const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
        const dep=(PR[a][2]+PR[b][2]+PR[c][2])/3;        // camera depth of the centroid (p3 is affine in the pivot)
        const lam=0.30+0.70*Math.abs(nrm[3*t]*L[0]+nrm[3*t+1]*L[1]+nrm[3*t+2]*L[2]);   // |n·L|: both sides lit
        tris.push({a,b,c,dep,lam}); }
      tris.sort((u,w)=>u.dep-w.dep);                     // far first
      for(const tr of tris){const pa=PR[tr.a],pb=PR[tr.b],pc=PR[tr.c],sh=tr.lam;
        mctx.fillStyle=mctx.strokeStyle=`rgb(${(base[0]*sh)|0},${(base[1]*sh)|0},${(base[2]*sh)|0})`;
        mctx.lineWidth=.6/k0;mctx.beginPath();mctx.moveTo(X3(pa),Y3(pa));mctx.lineTo(X3(pb),Y3(pb));mctx.lineTo(X3(pc),Y3(pc));mctx.closePath();mctx.fill();mctx.stroke();}   // stroke closes hairline seams
    } else {                                             // wireframe
      mctx.strokeStyle=chartCol(ci,ci===0?.16:.5);mctx.lineWidth=.5/k0;mctx.beginPath();
      for(let t=0;t<nT;t++){ if(ci===0&&hz&&hz[t]>=0)continue; const a=F[3*t],b=F[3*t+1],c=F[3*t+2],pa=PR[a],pb=PR[b],pc=PR[c];
        mctx.moveTo(X3(pa),Y3(pa));mctx.lineTo(X3(pb),Y3(pb));mctx.lineTo(X3(pc),Y3(pc));mctx.lineTo(X3(pa),Y3(pa));}mctx.stroke();}}
  if(sdfVis!=="off")for(const rc of ready)drawSdfField(mctx,rc,p3,X3,Y3,k0,sdfVis);   // SDF φ points / ∇φ vectors
  if(cellVis)for(const rc of ready)drawCellMethods(mctx,rc,p3,X3,Y3,k0);              // cell grid colored by chosen method
  const drawL=(sampDraw==="both"||sampDraw==="lines"),drawP=(sampDraw==="both"||sampDraw==="points");   // "draw" filter
  if(sampDraw!=="off")for(const rc of ready)for(const sp of rc.samp){const s0=p3(sp.C[0],sp.C[1],sp.C[2]),s1=p3(sp.P[0],sp.P[1],sp.P[2]);
    const rd=(sp.Rp!==sp.P)?p3(sp.Rp[0],sp.Rp[1],sp.Rp[2]):s1;   // read point (gate may snap it off Q)
    if(drawL){mctx.strokeStyle="rgba(120,140,165,.3)";mctx.lineWidth=.5/k0;mctx.beginPath();mctx.moveTo(X3(s0),Y3(s0));mctx.lineTo(X3(s1),Y3(s1));
      if(sp.Rp!==sp.P)mctx.lineTo(X3(rd),Y3(rd));mctx.stroke();}
    if(drawP)marker(mctx,X3(rd),Y3(rd),1.7,sampCol(sp),k0);}
  if(selSp){const sp=selSp.sp,cw=closestUV(selSp.rc,sp.P,true),                 // reference = TRUE nearest point to the QUERY P
      s0=p3(sp.C[0],sp.C[1],sp.C[2]),s1=p3(sp.P[0],sp.P[1],sp.P[2]),
      fs=p3(cw.foot[0],cw.foot[1],cw.foot[2]),sr=p3(sp.Rp[0],sp.Rp[1],sp.Rp[2]);
    mctx.strokeStyle="rgba(255,213,74,.3)";mctx.lineWidth=.7/k0;mctx.beginPath();mctx.moveTo(X3(s0),Y3(s0));mctx.lineTo(X3(s1),Y3(s1));mctx.stroke();  // faint: provenance (offset origin -> query)
    mctx.strokeStyle="#ffd54a";mctx.lineWidth=1.8/k0;mctx.beginPath();mctx.moveTo(X3(s1),Y3(s1));mctx.lineTo(X3(fs),Y3(fs));mctx.stroke();              // query -> TRUE nearest point
    marker(mctx,X3(fs),Y3(fs),2.6,"#ffd54a",k0);                                         // reference (nearest to the query)
    reticle(mctx,X3(sr),Y3(sr),3.6,"#fff",k0,1.4);}                                      // read point ring
  if(PB)drawProbeCell(mctx,PB,p3,X3,Y3,k0);           // the probe's owning cell (method-colored cube)
  if(PB)drawProbe3D(mctx,PB,p3,X3,Y3,k0);
  if(probe)drawGizmo(mctx,probe.Q,p3,X3,Y3,k0,gizmoL());   // translate gizmo at the probe
  mctx.restore();
  const _kx=pview[0].k,_tx=pview[0].x,_ty=pview[0].y;
  _pv={p3,X3,Y3,kx:_kx,tx:_tx,ty:_ty,ready,rect:v.mesh.getBoundingClientRect(),midX,
       scr:P=>{const s=p3(P[0],P[1],P[2]);return [_tx+_kx*X3(s), _ty+_kx*Y3(s)];}};   // world->CSS px for gizmo hit-test
  // ---- RIGHT: whole packed atlas, tinted by chart; per-chart proj dots (real=blue, off-surface=warm) + drift ----
  const AU=M.atlas.uv,ACH=M.atlas.chart,ATR=M.atlas.tris;
  const atlUV=vi=>toFin(ACH[vi]||0,[AU[2*vi],AU[2*vi+1]]);   // backdrop vert, in the same frame as the samples
  let ab=[1e30,1e30,-1e30,-1e30];for(let vi=0;vi<AU.length/2;vi++){const q=atlUV(vi),x=q[0],y=q[1];if(x<ab[0])ab[0]=x;if(y<ab[1])ab[1]=y;if(x>ab[2])ab[2]=x;if(y>ab[3])ab[3]=y;}
  const paneW=W-midX,aw=ab[2]-ab[0]||1,ah=ab[3]-ab[1]||1,SU=Math.min(paneW-48,H-48)/Math.max(aw,ah);
  const oxu=midX+(paneW-SU*aw)/2,oyu=(H-SU*ah)/2,XU=q=>oxu+SU*(q[0]-ab[0]),YU=q=>oyu+SU*(ab[3]-q[1]);
  mctx.save();mctx.beginPath();mctx.rect(midX,0,W-midX,H);mctx.clip();
  mctx.translate(pview[1].x,pview[1].y);mctx.scale(pview[1].k,pview[1].k);const k1=pview[1].k;
  _pv.uvScr=q=>[pview[1].x+pview[1].k*XU(q), pview[1].y+pview[1].k*YU(q)];   // atlas-uv -> CSS px (UV-pane picking)
  const nAT=ATR.length/3,natl=1+(ACH.length?Math.max.apply(null,ACH):0);
  for(let ch=0;ch<natl;ch++){mctx.strokeStyle=chartCol(ch,ch===0?.22:.6);mctx.lineWidth=.5/k1;mctx.beginPath();
    for(let t=0;t<nAT;t++){const a=ATR[3*t];if(ACH[a]!==ch)continue;const b=ATR[3*t+1],c=ATR[3*t+2];
      const pa=atlUV(a),pb=atlUV(b),pc=atlUV(c);
      mctx.moveTo(XU(pa),YU(pa));mctx.lineTo(XU(pb),YU(pb));mctx.lineTo(XU(pc),YU(pc));mctx.lineTo(XU(pa),YU(pa));}mctx.stroke();}
  if(sampDraw!=="off")for(const rc of ready)for(const sp of rc.samp){
    if(drawL){mctx.strokeStyle="rgba(200,210,225,.28)";mctx.lineWidth=.5/k1;mctx.beginPath();mctx.moveTo(XU(sp.ruv),YU(sp.ruv));mctx.lineTo(XU(sp.puv),YU(sp.puv));mctx.stroke();}
    if(drawP){marker(mctx,XU(sp.ruv),YU(sp.ruv),1.3,"rgba(90,170,225,.95)",k1);
      marker(mctx,XU(sp.puv),YU(sp.puv),1.7,sampCol(sp),k1);}}
  if(selSp){const sp=selSp.sp,tu=selSp.rc.toA(closestUV(selSp.rc,sp.P,true).uv);   // reference UV = nearest-to-query (not source)
    mctx.strokeStyle="#ffd54a";mctx.lineWidth=1.6/k1;mctx.beginPath();mctx.moveTo(XU(tu),YU(tu));mctx.lineTo(XU(sp.puv),YU(sp.puv));mctx.stroke();
    marker(mctx,XU(tu),YU(tu),2.4,"#ffd54a",k1);
    reticle(mctx,XU(sp.puv),YU(sp.puv),3.4,"#fff",k1,1.2);}
  if(PB)drawProbeUV(mctx,PB,XU,YU,k1);
  mctx.restore();
  mctx.fillStyle=UI.text;mctx.font="12px monospace";
  mctx.fillText("3D whole mesh · "+ready.length+"/"+natl+" charts · "+nsamp+" samples · offset "+(projOffset>=0?"+":"")+((projOffset/100)*3).toFixed(2)+" vox"+(projReady?"":"  (baking…)"),12,20);
  if(PB){const d=PB.dc,ij=d.cellIjk;mctx.fillStyle=PM_COL[d.chosen];   // probe's owning cell, at a glance
    mctx.fillText("▮ cell ("+ij[0]+","+ij[1]+","+ij[2]+") → "+PM_NAME[d.chosen]+"  E "+d.E_total.toFixed(3),12,36);}
  mctx.fillStyle=UI.text;
  mctx.fillText("packed atlas"+(XF?" (final frame)":"")+" · read "+cfg.field+" · gate "+cfg.gate+(cfg.sdfIter?` · sdf-iter τ${cfg.sdfDisTol} α${cfg.sdfIterA} ×${cfg.sdfIterN}`:"")+(cfg.newtRef?` · newton ε${cfg.newtThresh} ×${cfg.newtIterN} @${cfg.newtRes}`:"")+" · color "+cfg.colorBy,midX+12,20);
  mctx.fillStyle=UI.muted;
  mctx.fillText((probeArmed?"click the 3D view to drop the probe":(probe?"probe: drag gizmo axes to move · view navigates normally · ✕ removes":"3D: drag rotate · shift-drag pan · scroll zoom"))+"  |  dbl-click reset",12,H-12);
  const metricMax=useMetric?maxMetric:maxDrift;
  mctx.fillText((useMetric?cfg.colorBy:"drift")+"  max "+metricMax.toExponential(2)+(useMetric?"":("  mean "+meanDrift.toExponential(2)))+"  (uv)",midX+12,H-12);
  // categorical legend for the method map
  if(cfg.colorBy==="method"||cellVis){let lx=midX+12;const ly=38;mctx.font="11px monospace";
    for(let m=0;m<5;m++){mctx.fillStyle=PM_COL[m];mctx.fillRect(lx,ly-8,9,9);mctx.fillStyle="#9aa4af";mctx.fillText(PM_NAME[m],lx+13,ly);lx+=13+8*PM_NAME[m].length+10;}}
  const insp=$("#projinsp"); if(insp){ if(PB){insp.style.display="block";insp.innerHTML=inspectorHTML(PB.dc);}
    else insp.style.display="none"; }
  if(projSelRect){const r=projSelRect,x=Math.min(r.x0,r.x1),y=Math.min(r.y0,r.y1),w=Math.abs(r.x1-r.x0),h=Math.abs(r.y1-r.y0);   // box-select rubber band
    mctx.fillStyle="rgba(90,170,225,.12)";mctx.fillRect(x,y,w,h);mctx.strokeStyle="rgba(90,170,225,.9)";mctx.lineWidth=1;mctx.strokeRect(x,y,w,h);}
  if(focusArm&&!projSelRect){mctx.fillStyle="#5aa5e0";mctx.font="12px monospace";mctx.fillText("drag a box in the 3D view to focus",12,H-30);}
  const rh=$("#rhist"), rm=$("#rmem");
  if(rTab==="error"&&rh&&rh.style.display!=="none")drawProjHists();   // refresh the spectrum charts with this frame's samples
  else if(rTab==="memory"&&rm&&rm.style.display!=="none")renderMem();  // keep the newton-atlas line live
}

function updateProbeBtn(){ const b=$("#probebtn"); if(!b)return;
  if(probe){b.textContent="✕ probe";b.classList.add("on");b.title="remove the probe";}
  else if(probeArmed){b.textContent="click view…";b.classList.add("on");b.title="click in the 3D view to drop the probe";}
  else{b.textContent="🎯 probe";b.classList.remove("on");b.title="add a debug probe: click, then click in the 3D view; drag the gizmo to move it";} }
function updateMirrorBtn(){ const b=$("#mirrorbtn"); if(b)b.style.display=selSample?"inline-block":"none"; }
// resolve the currently-selected {ci,id} to the live {rc,sp}
function findSel(){ if(!selSample||!_pv)return null;
  for(const rc of _pv.ready)if(rc.ci===selSample.ci)for(const sp of (rc.samp||[]))if(sp.id===selSample.id)return {rc,sp}; return null; }
function selectSampleAt(cx,cy){ if(!_pv)return; let best=null,bd=9*9;   // 9px pick radius; empty click deselects
  const uvPane=cx>_pv.midX;                                            // right pane = UV/atlas, left = 3D
  for(const rc of _pv.ready)for(const sp of (rc.samp||[])){
    let dd; if(uvPane){ if(!_pv.uvScr)continue; const a=_pv.uvScr(sp.puv),b=_pv.uvScr(sp.ruv);   // pick either the read or real dot
      dd=Math.min((a[0]-cx)**2+(a[1]-cy)**2,(b[0]-cx)**2+(b[1]-cy)**2); }
    else { const q=_pv.scr(sp.Rp); dd=(q[0]-cx)**2+(q[1]-cy)**2; }
    if(dd<bd){bd=dd;best={ci:rc.ci,id:sp.id};} }
  selSample=best; updateMirrorBtn(); schedule(); }
// finalize a box-select in the 3D pane: verts whose projection falls in the rect -> new pivot + fit radius.
function focusBox(r){ if(!_pv||!_pv.ready)return; const xa=Math.min(r.x0,r.x1),xb=Math.max(r.x0,r.x1),ya=Math.min(r.y0,r.y1),yb=Math.max(r.y0,r.y1);
  let sx=0,sy=0,sz=0,n=0; const pts=[];
  for(const rc of _pv.ready){const rest=rc.topo.rest; for(let i=0;i<rest.length;i+=3){const p=[rest[i],rest[i+1],rest[i+2]],q=_pv.scr(p);
    if(q[0]>=xa&&q[0]<=xb&&q[1]>=ya&&q[1]<=yb){sx+=p[0];sy+=p[1];sz+=p[2];++n;pts.push(p);}}}
  if(!n)return; const piv=[sx/n,sy/n,sz/n]; let rad=0; for(const p of pts){const d=Math.hypot(p[0]-piv[0],p[1]-piv[1],p[2]-piv[2]);if(d>rad)rad=d;}
  projFocus={pivot:piv,radius:Math.max(rad,1e-6)}; pview[0]=makeView(); schedule(); }
function placeProbe(cx,cy){ if(!_pv)return; const {ready}=_pv; let best=null,bd=1e30;
  for(const rc of ready)for(const sp of (rc.samp||[])){const q=_pv.scr(sp.C),dd=(q[0]-cx)**2+(q[1]-cy)**2;if(dd<bd){bd=dd;best={rc,sp};}}
  if(!best||bd>60*60)return; const {rc,sp}=best,t=sp.t,nrm=rc.fld.nrm,vw=rc.proj?1/rc.proj.s:0;
  const Q=[sp.C[0]+0.5*vw*nrm[3*t], sp.C[1]+0.5*vw*nrm[3*t+1], sp.C[2]+0.5*vw*nrm[3*t+2]];
  probe={rc,Q}; updateProbeBtn(); schedule(); }

function projTick(){ if(!projAnim||!active||!M.done){_projRAF=null;return;}
  const t=(performance.now()-_projT0)/1000; projOffset=projAmp*Math.cos(2*Math.PI*projFreq*t);
  const sl=$("#projoff"); if(sl)sl.value=Math.round(projOffset); schedule(); _projRAF=requestAnimationFrame(projTick); }
function stopProjAnim(){ projAnim=false; _projRAF=null; const b=$("#projanim"); if(b){b.textContent="▶ animate";b.classList.remove("on");} }

wire("#scatter","onchange",e=>{scatterMode=e.target.value;selSample=null;updateMirrorBtn();schedule();});
wire("#tabTL","onclick",()=>setRTab("timeline"));
wire("#tabERR","onclick",()=>setRTab("error"));
wire("#tabMEM","onclick",()=>setRTab("memory"));
wire("#projoff","oninput",e=>{stopProjAnim();projOffset=parseFloat(e.target.value)||0;schedule();});   // manual offset (stops anim)
// debug-mode controls -- these write the MATH's config (projfield.cfg), not a view-local copy
wire("#dbggate","onchange",e=>{cfg.gate=e.target.value;schedule();});
wire("#dbgfield","onchange",e=>{cfg.field=e.target.value;schedule();});
wire("#dbgcolor","onchange",e=>{cfg.colorBy=e.target.value;schedule();});
wire("#probebtn","onclick",()=>{ if(probe){probe=null;probeArmed=false;} else {probeArmed=!probeArmed;} updateProbeBtn(); schedule(); });
wire("#mirrorbtn","onclick",()=>{ const s=findSel(); if(s){probe={rc:s.rc,Q:s.sp.P.slice()};probeArmed=false;updateProbeBtn();schedule();} });
wire("#cellvis","onchange",e=>{cellVis=e.target.checked;schedule();});
wire("#filledgeo","onchange",e=>{filledGeo=e.target.checked;schedule();});
wire("#sdfvis","onchange",e=>{sdfVis=e.target.value;schedule();});
wire("#sdfiter","onchange",e=>{cfg.sdfIter=e.target.checked;const s=$("#sdfitersub");if(s)s.classList.toggle("on",cfg.sdfIter);schedule();});
wire("#sdfdistol","oninput",e=>{cfg.sdfDisTol=parseFloat(e.target.value)||0.25;if(cfg.sdfIter)schedule();});
wire("#sdfitera","oninput",e=>{cfg.sdfIterA=parseFloat(e.target.value)||0.5;if(cfg.sdfIter)schedule();});
wire("#sdfitern","oninput",e=>{cfg.sdfIterN=parseInt(e.target.value)||8;if(cfg.sdfIter)schedule();});
wire("#newton","onchange",e=>{cfg.newtRef=e.target.checked;const s=$("#newtonsub");if(s)s.classList.toggle("on",cfg.newtRef);schedule();});
wire("#newteps","oninput",e=>{cfg.newtThresh=parseFloat(e.target.value)||0.01;if(cfg.newtRef)schedule();});
wire("#newtit","oninput",e=>{cfg.newtIterN=parseInt(e.target.value)||8;if(cfg.newtRef)schedule();});
wire("#newtres","onchange",e=>{cfg.newtRes=parseInt(e.target.value)||1024;if(cfg.newtRef)schedule();});   // res change -> surfTex rebuilds on next refine
wire("#sampdraw","onchange",e=>{sampDraw=e.target.value;schedule();});
wire("#focusbtn","onclick",()=>{focusArm=!focusArm;const b=$("#focusbtn");if(b)b.classList.toggle("on",focusArm);});
wire("#projanim","onclick",e=>{ projAnim=!projAnim; e.target.textContent=projAnim?"⏸ pause":"▶ animate"; e.target.classList.toggle("on",projAnim);
  if(projAnim){_projT0=performance.now(); if(!_projRAF)_projRAF=requestAnimationFrame(projTick);} else _projRAF=null; });
wire("#projamp","oninput",e=>{const v=parseFloat(e.target.value); if(isFinite(v))projAmp=Math.max(0,Math.min(100,v));});
wire("#projfreq","oninput",e=>{const v=parseFloat(e.target.value); if(isFinite(v)&&v>0)projFreq=v;});
function zoomPane(p,dir){ if(!active)return;
  const mc=$("#mesh"); if(!mc)return; const r=mc.getBoundingClientRect(),my=r.height*0.5;
  const v=pview[p], mx=(p===0?r.width*0.25:r.width*0.75);
  const nk=Math.max(0.2,Math.min(60,v.k*(dir>0?1.3:1/1.3))),ef=nk/v.k;
  v.x=mx-ef*(mx-v.x); v.y=my-ef*(my-v.y); v.k=nk; schedule(); }
for(const [sel,p,d] of [["#zLp",0,1],["#zLm",0,-1],["#zRp",1,1],["#zRm",1,-1]]){
  const b=$(sel); if(b)b.addEventListener("click",()=>zoomPane(p,d)); }
(function dragPanel(){ const pan=$("#projpanel"),hd=pan&&pan.querySelector(".hd"); if(!hd)return; let d=null;
  hd.addEventListener("pointerdown",e=>{const cs=getComputedStyle(pan);
    d={sx:e.clientX,sy:e.clientY,l:parseFloat(cs.left)||0,t:parseFloat(cs.top)||0};hd.setPointerCapture(e.pointerId);e.preventDefault();});
  hd.addEventListener("pointermove",e=>{if(!d)return;pan.style.left=(d.l+e.clientX-d.sx)+"px";pan.style.top=(d.t+e.clientY-d.sy)+"px";pan.style.right="auto";});
  hd.addEventListener("pointerup",()=>{d=null;}); })();

const projPane=(clientX,rect)=>(clientX-rect.left)<rect.width/2?0:1;   // 0=3D left, 1=UV right
function showZoomBtns(on){ for(const sel of ["#zoomL","#zoomR"]){const el=$(sel);if(el)el.style.display=on?"flex":"none";} }

export const mode={
  id:"project", label:"projection",
  icon:`<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="3"/><circle cx="12" cy="12" r="8"/>
        <path d="M12 1v3M12 20v3M1 12h3M20 12h3"/></svg>`,
  chrome:{ribbon:0,transport:0,right:1,inset:0,legend:0,panel:"#projpanel"},
  avail:m=>m.done,

  enter(){ active=true;
    ensureProjDecoded();                                   // deviation #3: this mode owns the cell schema
    M.inspect=null; M.playhead=Math.max(0,M.frames.length-1);   // the old proj entry jumped to the last frame
    setRTab("error"); showZoomBtns(true);
    updateProbeBtn(); updateMirrorBtn(); schedule(); },
  exit(){ stopProjAnim(); active=false; setRTab("timeline"); showZoomBtns(false); },

  draw,

  onPointer(type,e,v){
    const r=v.mesh.getBoundingClientRect();
    if(type==="down"){ const pi=projPane(e.clientX,r);      // left=rotate(3D)/shift=pan, right=pan
      if(pi===0){ const cx=e.clientX-r.left,cy=e.clientY-r.top;
        if(focusArm){pdrag={pi,x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,rect:true};
          projSelRect={x0:cx,y0:cy,x1:cx,y1:cy};try{v.mesh.setPointerCapture(e.pointerId);}catch(_){}return;}   // box-select drag
        if(probeArmed){placeProbe(cx,cy);probeArmed=false;updateProbeBtn();return;}   // armed: this click drops the probe
        if(probe&&_pv&&_pv.scr){const L=gizmoL(),Qs=_pv.scr(probe.Q);let ax=-1,hd=13;  // else grab a gizmo axis?
          for(let a=0;a<3;a++){const ev=[0,0,0];ev[a]=1;const es=_pv.scr([probe.Q[0]+L*ev[0],probe.Q[1]+L*ev[1],probe.Q[2]+L*ev[2]]);
            const d=distPtSeg(cx,cy,Qs,es);if(d<hd){hd=d;ax=a;}}
          if(ax>=0){pdrag={pi,x:e.clientX,y:e.clientY,gizmo:ax};try{v.mesh.setPointerCapture(e.pointerId);}catch(_){}return;}}}
      pdrag={pi,x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,rot:(pi===0&&!e.shiftKey)};   // else navigate normally
      try{v.mesh.setPointerCapture(e.pointerId);}catch(_){}
      return; }

    if(type==="move"){ if(!pdrag)return;
      const dx=e.clientX-pdrag.x,dy=e.clientY-pdrag.y;pdrag.x=e.clientX;pdrag.y=e.clientY;
      if(pdrag.rect){projSelRect.x1=e.clientX-r.left;projSelRect.y1=e.clientY-r.top;schedule();return;}
      if(pdrag.gizmo!=null){ if(pdrag.gizmo>=0&&probe&&_pv&&_pv.scr){const a=pdrag.gizmo,ev=[0,0,0];ev[a]=1;const L=gizmoL();
          const Qs=_pv.scr(probe.Q),es=_pv.scr([probe.Q[0]+L*ev[0],probe.Q[1]+L*ev[1],probe.Q[2]+L*ev[2]]);
          const dex=es[0]-Qs[0],dey=es[1]-Qs[1],den=dex*dex+dey*dey||1,t=L*(dx*dex+dy*dey)/den;
          probe.Q[a]+=t;schedule();} return;}
      if(pdrag.rot)cam.orbit(dx,dy); else {pview[pdrag.pi].x+=dx;pview[pdrag.pi].y+=dy;}
      schedule(); return; }

    if(type==="up"||type==="cancel"){
      if(pdrag&&pdrag.rect){ if(projSelRect)focusBox(projSelRect); projSelRect=null;focusArm=false;
        const b=$("#focusbtn");if(b)b.classList.remove("on");pdrag=null;schedule();return; }   // finalize box-select
      // a CLICK (no drag, not a gizmo grab / probe placement) in EITHER pane -> select nearest sample
      if(pdrag&&pdrag.gizmo==null&&!probeArmed&&Math.hypot(e.clientX-pdrag.x0,e.clientY-pdrag.y0)<4)
        selectSampleAt(e.clientX-r.left,e.clientY-r.top);
      pdrag=null;v.mesh.style.cursor="grab";return; }

    if(type==="dblclick"){ const pi=projPane(e.clientX,r);   // reset view (+ clear focus)
      pview[pi]=makeView(); if(pi===0){cam.rot[0]=.5;cam.rot[1]=.6;projFocus=null;} schedule(); }
  },

  onWheel(e,v){ e.preventDefault();                          // per-pane cursor-anchored zoom (canvas space)
    const r=v.mesh.getBoundingClientRect(),mx=e.clientX-r.left,my=e.clientY-r.top,vw=pview[mx<r.width/2?0:1];
    const nk=Math.max(0.2,Math.min(60,vw.k*Math.exp(-e.deltaY*0.0015))),ef=nk/vw.k;
    vw.x=mx-ef*(mx-vw.x);vw.y=my-ef*(my-vw.y);vw.k=nk;schedule(); },

  onKey(){}
};
export default mode;
