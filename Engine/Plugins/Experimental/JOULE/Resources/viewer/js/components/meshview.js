"use strict";

import {analyzeMesh,overlaySegs,markers,CLASSES,classCSS} from "./health.js";
import {crosshair} from "../core/draw2d.js";

const EDGE_HALO="rgba(0,0,0,.62)";
const MAX_MARKERS=2000;              // per type, per the brief -- reticles are for localizing, not counting
// source stays ASCII; the glyphs the panel prints live here as escapes
const DASH="\u2014", DEG="\u00b0", DOT=" \u00b7 ";

export function createMeshPanel(opts){
  const o=opts||{};
  const onChange=typeof o.onChange==="function"?o.onChange:()=>{};
  const state={mesh:null,label:"",result:null,computing:false,error:null,
               enabled:Object.assign({border:true,nonmanifold:true,split:false,uvseam:false,
                                      orientation:false,bowtie:true,pinch:true,tjunction:true,
                                      sliver:true,degen:true,inverted:false},o.enabled||{}),
               sliverAngleDeg:5.0, degenAreaLog:-10, tjunTolRel:1e-4};

  const el=document.createElement("div");
  el.className="ppanel mvpanel";
  el.style.display="none";
  el.innerHTML=
    '<div class="hd" data-drag>'+(o.title||"mesh health")+' <span class="mvsub"></span></div>'+
    '<button type="button" class="pbtn" data-compute>analyze mesh</button>'+
    '<div class="mvsum">(not computed)</div>'+
    '<div class="mvrows"></div>'+
    '<div class="mvthr">'+
      '<label title="a triangle is a SLIVER when its smallest corner angle falls below this">sliver &ang;'+
        '<input type="range" class="rng" data-sliver min="0.1" max="30" step="0.1" value="5">'+
        '<b data-sliverv>5.0&deg;</b></label>'+
      '<label title="a triangle is DEGENERATE when its area falls to 10^e times r^2 (r = half the bbox diagonal)">degen 10^'+
        '<input type="range" class="rng" data-degen min="-14" max="-6" step="1" value="-10">'+
        '<b data-degenv>-10</b></label>'+
    '</div>';

  const $=s=>el.querySelector(s);
  const rowsEl=$(".mvrows"), sumEl=$(".mvsum"), subEl=$(".mvsub");
  const rowCount={};
  for(const c of CLASSES){
    const row=document.createElement("label");
    row.className="mvrow";row.title=c.kind==="edge"?"draw these edges on the 3D view":"draw a pulsing reticle at each";
    const cb=document.createElement("input");cb.type="checkbox";cb.checked=!!state.enabled[c.key];
    cb.onchange=()=>{state.enabled[c.key]=cb.checked;syncPulse();onChange();};
    const sw=document.createElement("i");sw.className="mvsw";sw.style.background=classCSS(c.key,1);
    const nm=document.createElement("span");nm.className="nm";nm.textContent=c.label;
    const ct=document.createElement("b");ct.className="ct";ct.textContent=DASH;
    row.appendChild(cb);row.appendChild(sw);row.appendChild(nm);row.appendChild(ct);
    rowsEl.appendChild(row);rowCount[c.key]=ct;}

  // ---- thresholds: live, and they re-run ONLY the quality pass (the weld/edge structure is cached)
  const sl=$("[data-sliver]"),slv=$("[data-sliverv]"),dg=$("[data-degen]"),dgv=$("[data-degenv]");
  sl.oninput=()=>{state.sliverAngleDeg=parseFloat(sl.value);slv.textContent=state.sliverAngleDeg.toFixed(1)+DEG;refresh(true);};
  dg.oninput=()=>{state.degenAreaLog=parseInt(dg.value,10);dgv.textContent=String(state.degenAreaLog);refresh(true);};
  $("[data-compute]").onclick=()=>panel.compute();

  // ---- drag by the header (the .ppanel header already advertises cursor:move)
  const hd=$("[data-drag]");let drag=null;
  hd.addEventListener("pointerdown",e=>{drag={x:e.clientX,y:e.clientY,l:el.offsetLeft,t:el.offsetTop};
    hd.setPointerCapture(e.pointerId);e.preventDefault();});
  hd.addEventListener("pointermove",e=>{if(!drag)return;
    el.style.left=(drag.l+e.clientX-drag.x)+"px";el.style.top=(drag.t+e.clientY-drag.y)+"px";});
  hd.addEventListener("pointerup",()=>{drag=null;});
  hd.addEventListener("pointercancel",()=>{drag=null;});

  // ---- pulse ticker: only while a point class with markers is on screen
  let raf=0;
  function syncPulse(){
    const want=!!state.result&&CLASSES.some(c=>c.kind==="point"&&state.enabled[c.key]&&state.result.counts[c.count]>0);
    if(want&&!raf)raf=requestAnimationFrame(tick);
    if(!want&&raf){cancelAnimationFrame(raf);raf=0;}}
  function tick(){raf=0;onChange();syncPulse();}

  function refresh(recomputeOnly){
    const r=state.result;
    if(!r){sumEl.textContent=state.error?("failed: "+state.error):"(not computed)";
      sumEl.className="mvsum";
      for(const c of CLASSES)rowCount[c.key].textContent=DASH;
      onChange();return;}
    if(recomputeOnly)r.recompute({sliverAngleDeg:state.sliverAngleDeg,degenAreaLog:state.degenAreaLog,tjunTolRel:state.tjunTolRel});
    for(const c of CLASSES){const n=r.counts[c.count]|0;
      rowCount[c.key].textContent=n?String(n):"0";
      rowCount[c.key].className="ct"+(n?" bad":"");}
    // The headline is the predicate, not a number: watertight = no borders AND no non-manifold edges.
    const wt=r.counts.watertight;
    sumEl.className="mvsum "+(wt?"ok":"bad");
    sumEl.textContent=(wt?"watertight":"NOT watertight")+DOT+r.counts.components+
      " comp"+(r.counts.boundaryLoops?DOT+r.counts.boundaryLoops+" loop"+(r.counts.boundaryLoops===1?"":"s"):"")+
      DOT+r.nWelded+"/"+r.nV+"V welded";
    syncPulse();onChange();}

  const panel={el,state,
    compute(){
      if(!state.mesh){state.error="no mesh";refresh(false);return null;}
      if(state.computing)return null;
      state.computing=true;state.error=null;
      sumEl.textContent="analyzing...";
      requestAnimationFrame(()=>requestAnimationFrame(()=>{
        try{
          state.result=analyzeMesh(state.mesh,{sliverAngleDeg:state.sliverAngleDeg,
            degenAreaLog:state.degenAreaLog,tjunTolRel:state.tjunTolRel});
        }catch(err){state.result=null;state.error=(err&&err.message)||String(err);console.error("analyzeMesh failed",err);}
        state.computing=false;refresh(false);}));
      return null;},
    setMesh(mesh,label){
      if(mesh===state.mesh){if(label!=null&&label!==state.label){state.label=label;subEl.textContent=label;}return;}
      state.mesh=mesh||null;state.label=label||"";state.result=null;state.error=null;
      subEl.textContent=state.label;
      refresh(false);},
    show(v){el.style.display=v?"block":"none";if(!v&&raf){cancelAnimationFrame(raf);raf=0;}else syncPulse();},
    destroy(){if(raf)cancelAnimationFrame(raf);raf=0;if(el.parentNode)el.parentNode.removeChild(el);}};

  if(o.host)o.host.appendChild(el);
  return panel;
}

export function drawHealthOverlays(view,camera,mesh,state,opts){
  const o=opts||{}, ctx=o.ctx||(view&&view.mctx);
  if(!ctx||!camera||!state||!state.result)return null;
  if(mesh&&state.mesh&&mesh!==state.mesh)return null;
  const r=state.result;
  const ox=o.ox||0, oy=o.oy||0, s=o.s==null?1:o.s, k=o.k==null?1:o.k;
  const pr=camera.project;
  const t=o.t==null?performance.now()/1000:o.t;
  const drawn={edges:0,points:0};

  // ---- edge classes: black halo under the colored stroke, one path per class ----
  ctx.lineJoin="round";ctx.lineCap="round";
  for(const c of CLASSES){
    if(c.kind!=="edge"||!state.enabled[c.key])continue;
    const segs=overlaySegs(r,c.key);
    if(!segs.length)continue;
    const P=new Path2D();
    for(let i=0;i<segs.length;i+=6){
      const p0=pr(segs[i],segs[i+1],segs[i+2]), p1=pr(segs[i+3],segs[i+4],segs[i+5]);
      P.moveTo(ox+s*p0[0],oy-s*p0[1]);P.lineTo(ox+s*p1[0],oy-s*p1[1]);}
    ctx.strokeStyle=EDGE_HALO;ctx.lineWidth=3.2/k;ctx.stroke(P);
    ctx.strokeStyle=classCSS(c.key,.95);ctx.lineWidth=1.5/k;ctx.stroke(P);
    drawn.edges+=segs.length/6;}

  // ---- point classes: pulsing screen-space reticles, constant size, drawn last, no depth test ----
  const R=6+2*(0.5+0.5*Math.sin(t*4));
  for(const c of CLASSES){
    if(c.kind!=="point"||!state.enabled[c.key])continue;
    const pts=markers(r,c.key,MAX_MARKERS);
    if(!pts.length)continue;
    const col=classCSS(c.key,.95);
    for(let i=0;i<pts.length;i+=3){
      const p=pr(pts[i],pts[i+1],pts[i+2]), X=ox+s*p[0], Y=oy-s*p[1];
      crosshair(ctx,X,Y,R,"rgba(0,0,0,.55)",k,2.6);         // halo first, same geometry
      crosshair(ctx,X,Y,R,col,k,1.3);
      ctx.fillStyle=col;ctx.beginPath();ctx.arc(X,Y,1.6/k,0,6.29);ctx.fill();}
    drawn.points+=pts.length/3;}
  return drawn;
}

// True when the panel currently wants animation frames (a mode can use this to keep repainting).
export function isPulsing(state){
  return !!(state&&state.result&&CLASSES.some(c=>c.kind==="point"&&state.enabled[c.key]&&state.result.counts[c.count]>0));}

export default {createMeshPanel,drawHealthOverlays,isPulsing};
