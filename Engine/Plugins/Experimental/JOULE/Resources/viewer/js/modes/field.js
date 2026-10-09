"use strict";

import {M, schedule} from "../model.js";
import {makeCamera, makeView, applyWheelZoom, fitView, pickMeshAt, radiusFrom} from "../core/math.js";
import {boundaryEdges} from "../core/metrics.js";
import {resizeAndClear} from "../core/gl.js";
import {drawVoxels, drawDepthLegend, depthHistogram} from "../components/voxelview.js";
import {createMeshPanel, drawHealthOverlays} from "../components/meshview.js";
import {centerLabel, hairline} from "../core/draw2d.js";

const NUM=new Intl.NumberFormat("en-US");

// ---------- mode-local view state (a mode owns its camera; nothing global does) ----------
const cam=makeCamera(0.5,0.6);
const view=makeView();
let drag=null;                       // {x,y,pan}
let showLattice=true, showWire=true, showHealth=true, showOthers=true;
let panel=null;
let legendSaved=null;                // the chrome legend's own text, restored on exit
let selId=null, pinned=false;        // pinned = the user picked a component (chip or click); else follow latest
let chipsEl=null;
let _scr=null;                       // last draw's {ox,oy,s} -- the click hit-test maps through this

let _pc=null,_pcSig="";
function pathCache(sig){if(sig!==_pcSig){_pcSig=sig;_pc={};}return _pc;}

function entries(){
  const chartOf={}; for(const c of M.charts){chartOf[c.topo]="chart "+c.i;}
  const fits=[];
  for(const id of Object.keys(M.field)){
    const fld=M.field[id], topo=M.topo[id];
    if(!topo||!topo.rest)continue;
    fits.push({id,fld,topo});}
  // newest first, keep the first fit seen per region, restore stream order
  const keep=[];
  for(let i=fits.length-1;i>=0;i--){
    const bb=meshBB(fits[i].topo);
    const c=[(bb[0]+bb[3])/2,(bb[1]+bb[4])/2,(bb[2]+bb[5])/2];
    const r=0.5*Math.hypot(bb[3]-bb[0],bb[4]-bb[1],bb[5]-bb[2]);
    let superseded=false;
    for(const kp of keep){
      if(Math.hypot(kp.c[0]-c[0],kp.c[1]-c[1],kp.c[2]-c[2])<=Math.max(r,kp.r,1e-9)){superseded=true;break;}}
    if(!superseded)keep.push({f:fits[i],c,r});}
  keep.reverse();
  const out=[], seen=new Set();
  let n=0;
  for(const kp of keep){
    const {id,fld,topo}=kp.f;
    seen.add(String(id));
    n++;
    out.push({id,fld,topo,_c:kp.c,_r:kp.r,label:chartOf[id]||(keep.length>1?"field "+n:"field"),
      title:"current field · topology snapshot #"+id
        +(topo.F?" · "+NUM.format(topo.F.length/3)+" faces":""),
      latest:fld===M.lastField});}
  for(const c of M.charts){
    if(seen.has(String(c.topo)))continue;
    const topo=M.topo[c.topo];
    if(!topo||!topo.rest)continue;
    const bb=meshBB(topo);
    const cc=[(bb[0]+bb[3])/2,(bb[1]+bb[4])/2,(bb[2]+bb[5])/2];
    const cr=0.5*Math.hypot(bb[3]-bb[0],bb[4]-bb[1],bb[5]-bb[2]);
    const holder=out.find(e=>e._c&&
      Math.hypot(e._c[0]-cc[0],e._c[1]-cc[1],e._c[2]-cc[2])<=Math.max(cr,e._r,1e-9));
    if(holder){if(!chartOf[holder.id])holder.label="chart "+c.i;continue;}
    out.push({id:String(c.topo),fld:null,topo,label:"chart "+c.i,
      title:"partition chart "+c.i+" · topology snapshot #"+c.topo+" · no field fitted (clean disk)",
      latest:false});}
  return out;
}
function pick(){
  const es=entries();
  if(!es.length)return null;
  if(pinned&&selId!=null){const hit=es.find(e=>String(e.id)===String(selId));if(hit)return hit;}
  return es.find(e=>e.latest)||es[es.length-1];
}

function meshBB(topo){
  if(topo._mbRest===topo.rest)return topo._mb;
  const p=topo.rest;
  let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  for(let i=0;i<p.length;i+=3)for(let d=0;d<3;d++){const c=p[i+d];if(c<mn[d])mn[d]=c;if(c>mx[d])mx[d]=c;}
  if(mn[0]>mx[0]){mn=[0,0,0];mx=[0,0,0];}
  topo._mb=[mn[0],mn[1],mn[2],mx[0],mx[1],mx[2]];topo._mbRest=topo.rest;
  return topo._mb;
}
function leavesBB(fld){
  const leaves=fld&&fld.leaves||null;
  if(!leaves||!leaves.length)return null;
  if(fld._lbbSrc===leaves)return fld._lbb;
  let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  for(const L of leaves){if(!L)continue;
    for(let d=0;d<3;d++){if(L[d]<mn[d])mn[d]=L[d];if(L[3+d]>mx[d])mx[d]=L[3+d];}}
  fld._lbb=mn[0]>mx[0]?null:[mn[0],mn[1],mn[2],mx[0],mx[1],mx[2]];fld._lbbSrc=leaves;
  return fld._lbb;
}
function fitBall(topo,fld,includeLeaves){
  const bb=meshBB(topo);
  const c=[(bb[0]+bb[3])/2,(bb[1]+bb[4])/2,(bb[2]+bb[5])/2];
  let R=Math.max(radiusFrom(c,bb),1e-9);
  if(includeLeaves){const lb=leavesBB(fld);if(lb)R=Math.max(R,radiusFrom(c,lb));}
  return {c,R};
}
// Ghosts on: radius grows over the other components; the pivot stays on the SELECTED one.
function fitAll(es,selE,includeLeaves){
  const fb=fitBall(selE.topo,selE.fld,includeLeaves);
  for(const e of es){
    if(e===selE)continue;
    fb.R=Math.max(fb.R,radiusFrom(fb.c,meshBB(e.topo)));}
  return fb;
}

// ---------- the health panel (created on first entry, never on module load) ----------
function ensurePanel(){
  if(panel)return panel;
  const host=document.querySelector(".stage");
  panel=createMeshPanel({host,title:"mesh health",onChange:()=>schedule()});
  return panel;
}

// ---------- component selector (same chip strip as genus) ----------
function ensureChips(){
  if(chipsEl)return chipsEl;
  chipsEl=document.createElement("div");chipsEl.className="gchips";chipsEl.style.display="none";
  const host=document.querySelector(".stage");if(host)host.appendChild(chipsEl);
  return chipsEl;
}
let _chipSig=null;
function buildChips(es,cur){
  if(!chipsEl)return;
  const sig=es.map(e=>e.id+(e.latest?"*":"")+e.label).join(",")+"|"+(cur?cur.id:"")+"|"+pinned;
  if(sig===_chipSig)return;
  _chipSig=sig;
  chipsEl.innerHTML="";
  const auto=document.createElement("button");
  auto.type="button";auto.className="gchip"+(pinned?"":" on");auto.textContent="auto";
  auto.title="follow the most recent lattice fit";
  auto.onclick=()=>{pinned=false;schedule();};
  chipsEl.appendChild(auto);
  for(const e of es){
    const b=document.createElement("button");
    b.type="button";b.className="gchip"+(cur&&String(cur.id)===String(e.id)&&pinned?" on":"");
    b.textContent=e.label+(e.fld?"":" (no field)")+(e.latest?" ●":"");
    b.title=e.title||"";
    b.onclick=()=>{pinned=true;selId=e.id;schedule();};
    chipsEl.appendChild(b);}
  chipsEl.style.display=es.length>1?"flex":"none";
}
function cycle(dir){
  const es=entries();if(es.length<2)return;
  const cur=pick();let i=es.findIndex(e=>String(e.id)===String(cur.id));
  i=(i+dir+es.length)%es.length;
  pinned=true;selId=es[i].id;schedule();
}

// ---------- chrome legend: retarget the shared turbo ramp to mean DEPTH while we own it ----------
function setLegend(on,hist){
  const lbl=document.querySelector("#leglbl"),lo=document.querySelector("#leglo"),hi=document.querySelector("#leghi");
  if(!lbl||!lo||!hi)return;
  if(on){
    if(!legendSaved)legendSaved={lbl:lbl.textContent,lo:lo.textContent,hi:hi.textContent};
    lbl.textContent="voxel lattice depth";
    lo.textContent=hist?("depth "+hist.dmin):"coarse";
    hi.textContent=hist?("depth "+hist.dmax):"fine";
  }else if(legendSaved){
    lbl.textContent=legendSaved.lbl;lo.textContent=legendSaved.lo;hi.textContent=legendSaved.hi;
    legendSaved=null;}
}

export const mode={
  id:"field", label:"field",
  icon:`<svg viewBox="0 0 24 24"><rect x="3" y="3" width="18" height="18" rx="1"/>
        <path d="M9 3v18M15 3v18M3 9h18M3 15h18"/></svg>`,
  chrome:{ribbon:false,transport:false,right:false,inset:false,legend:true,panel:null},
  avail:m=>Object.keys(m.field).length>0,

  enter(){ ensurePanel().show(showHealth); ensureChips(); setLegend(true,null); },
  exit(){ if(panel)panel.show(false); if(chipsEl)chipsEl.style.display="none"; _chipSig=null; setLegend(false,null); },

  draw(v){
    const mctx=v.mctx;
    v.clear();                                                   // full-redraw mode: always draws something
    if(v.glctx)resizeAndClear(v.glctx,v.w*v.dpr,v.h*v.dpr);      // FIELD is 2d-only; don't leave another mode's GL on screen
    const es=entries();
    const sel=pick();
    if(!sel){centerLabel(mctx,"waiting for a field event",v.w,v.h);return;}
    buildChips(es,sel);
    const {id,fld,topo}=sel;
    const F=topo.F, rest=topo.rest;
    const label=sel.label;

    ensurePanel().setMesh(topo,label+(F?" \u00b7 "+NUM.format(F.length/3)+"F":""));
    panel.show(showHealth);

    const fb=(showOthers&&es.length>1)?fitAll(es,sel,showLattice):fitBall(topo,fld,showLattice);
    cam.setPivot(fb.c);
    const f=fitView([-fb.R,-fb.R,fb.R,fb.R],v.w,v.h,34,0);
    _scr={ox:f.ox,oy:f.oy,s:f.s};
    const k=view.k, ox=f.ox, oy=f.oy, s=f.s;
    const pr=cam.project;
    const sig=String(id)+"|"+cam.rot[0]+","+cam.rot[1]+"|"+fb.c[0]+","+fb.c[1]+","+fb.c[2]
      +"|"+ox+","+oy+","+s+"|"+es.length;
    const PC=pathCache(sig);

    mctx.save();
    mctx.translate(view.x,view.y);mctx.scale(k,k);
    mctx.lineJoin="round";mctx.lineCap="round";

    // ---- the lattice, behind the surface (it is the volume the surface sits in) ----
    let stats=null;
    if(showLattice&&fld){
      const cutsOn=!!(document.querySelector("#cutplanes")||{}).checked;   // shared display-menu toggle
      stats=drawVoxels(v,cam,fld,{ox,oy,s,k,topo,alpha:0.62,lineWidth:hairline(0.7,1,v.dpr),cuts:cutsOn,
        sig,cache:(fld._dvc=fld._dvc||{})});}

    // ---- the OTHER components, ghosted for context (capped: they are orientation, not the subject) ----
    if(showOthers&&es.length>1){
      let gc=PC.ghost;
      if(!gc){
        const G=new Path2D();let gtris=0;
        for(const e of es){
          if(String(e.id)===String(id))continue;
          const gf=e.topo.F,gr=e.topo.rest;if(!gf)continue;
          const nT=gf.length/3;
          if(gtris+nT>200000){gtris=-1;break;}                 // wire past this is solid noise
          gtris+=nT;
          // lineTo back to the start, not closePath: Chrome's Path2D.closePath is O(path length) (quadratic build)
          for(let t=0;t<gf.length;t+=3){
            const a=3*gf[t],b=3*gf[t+1],c=3*gf[t+2];
            const pa=pr(gr[a],gr[a+1],gr[a+2]),pb=pr(gr[b],gr[b+1],gr[b+2]),pc=pr(gr[c],gr[c+1],gr[c+2]);
            const xa=ox+s*pa[0],ya=oy-s*pa[1];
            G.moveTo(xa,ya);G.lineTo(ox+s*pb[0],oy-s*pb[1]);
            G.lineTo(ox+s*pc[0],oy-s*pc[1]);G.lineTo(xa,ya);}}
        gc=PC.ghost={P:gtris>=0?G:null};}
      if(gc.P){mctx.strokeStyle="rgba(107,120,134,.20)";mctx.lineWidth=hairline(0.5,k,v.dpr);mctx.stroke(gc.P);}
      else{ // too heavy for full wire: at least mark each ghost's bounds so the components are visible
        for(const e of es){if(String(e.id)===String(id))continue;
          const gb=fitBall(e.topo,e.fld,false),p0=pr(gb.c[0],gb.c[1],gb.c[2]);
          mctx.strokeStyle="rgba(107,120,134,.35)";mctx.lineWidth=1/k;
          mctx.beginPath();mctx.arc(ox+s*p0[0],oy-s*p0[1],s*gb.R,0,6.29);mctx.stroke();}}}

    // ---- rest surface: faint wireframe, boundary edges emphasized ----
    if(F&&F.length){
      const nT=F.length/3;
      if(showWire&&nT<=150000){
        let P=PC.wire;
        if(!P){
          P=PC.wire=new Path2D();
          for(let t=0;t<F.length;t+=3){
            const a=3*F[t],b=3*F[t+1],c=3*F[t+2];
            const pa=pr(rest[a],rest[a+1],rest[a+2]),pb=pr(rest[b],rest[b+1],rest[b+2]),pc=pr(rest[c],rest[c+1],rest[c+2]);
            const xa=ox+s*pa[0],ya=oy-s*pa[1],xb=ox+s*pb[0],yb=oy-s*pb[1],xc=ox+s*pc[0],yc=oy-s*pc[1];
            P.moveTo(xa,ya);P.lineTo(xb,yb);P.lineTo(xc,yc);P.lineTo(xa,ya);}}   // lineTo, not closePath (see ghost)
        mctx.strokeStyle="rgba(201,211,222,.34)";mctx.lineWidth=hairline(0.6,k,v.dpr);mctx.stroke(P);}
      const be=boundaryEdges(F);
      if(be.length){
        let B=PC.bnd;
        if(!B){
          B=PC.bnd=new Path2D();
          for(let i=0;i<be.length;i+=2){const a=3*be[i],b=3*be[i+1];
            const pa=pr(rest[a],rest[a+1],rest[a+2]),pb=pr(rest[b],rest[b+1],rest[b+2]);
            B.moveTo(ox+s*pa[0],oy-s*pa[1]);B.lineTo(ox+s*pb[0],oy-s*pb[1]);}}
        mctx.strokeStyle="rgba(0,0,0,.55)";mctx.lineWidth=3.0/k;mctx.stroke(B);
        mctx.strokeStyle="rgba(255,170,30,.95)";mctx.lineWidth=1.6/k;mctx.stroke(B);}}

    // ---- health overlays last: nothing may draw over a reticle ----
    if(showHealth)drawHealthOverlays(v,cam,topo,panel.state,{ox,oy,s,k});
    mctx.restore();

    // ---- screen-space chrome (outside the pan/zoom transform) ----
    const hist=fld?depthHistogram(fld):null;
    setLegend(true,hist);
    if(stats&&stats.hist)drawDepthLegend(mctx,stats,v.w-118,12,{title:"leaf depth"});
    mctx.font="11px ui-monospace,Menlo,Consolas,monospace";
    mctx.fillStyle="#6b7886";
    const bits=[label+(es.length>1?" ("+es.length+" components)":"")];
    if(stats){
      if(stats.mode==="adaptive")bits.push(stats.drawn<stats.leaves
        ? NUM.format(stats.drawn)+"/"+NUM.format(stats.leaves)+" leaves (capped)"
        : NUM.format(stats.leaves)+" leaves");
      else if(stats.mode==="uniform")bits.push("uniform "+fld.res+"^3");
      if(stats.hist)bits.push("depth "+stats.hist.dmin+"-"+stats.hist.dmax);
      if(stats.cuts)bits.push(NUM.format(stats.cuts-(stats.cutsGrown||0)-(stats.cutsInsulated||0))+" cut faces"
        +(stats.cutsGrown?" + "+NUM.format(stats.cutsGrown)+" collar":"")
        +(stats.cutsInsulated?" + "+NUM.format(stats.cutsInsulated)+" insulated":""));}
    else if(!showLattice)bits.push("lattice hidden");
    bits.push("[g] lattice  [m] wire  [h] health  [c] cut planes  [o] others  [[/]] component");
    mctx.fillText(bits.join("  \u00b7  "),12,v.h-12);
  },

  onPointer(type,e,v){
    if(type==="down"){drag={x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,
        t0:(typeof performance!=="undefined"?performance.now():Date.now()),
        pan:e.button===1||e.shiftKey,moved:false};
      try{v.mesh.setPointerCapture(e.pointerId);}catch(_){}}
    else if(type==="move"){if(!drag)return;
      const dx=e.clientX-drag.x, dy=e.clientY-drag.y;
      drag.x=e.clientX;drag.y=e.clientY;
      if(Math.hypot(e.clientX-drag.x0,e.clientY-drag.y0)>4)drag.moved=true;
      if(drag.pan){view.x+=dx;view.y+=dy;}else cam.orbit(dx,dy);
      schedule();}
    else if(type==="up"||type==="cancel"){
      const d=drag;drag=null;
      if(type!=="up"||!d||!_scr)return;
      const dt=(typeof performance!=="undefined"?performance.now():Date.now())-d.t0;
      if(d.moved||dt>250)return;                               // that was an orbit, not a pick
      // a true CLICK selects the component under the cursor (same interaction as genus mode)
      const rect=v.mesh.getBoundingClientRect();
      const mx=e.clientX-rect.left, my=e.clientY-rect.top;
      const f=_scr, k=view.k, pr=cam.project;
      const toScreen=(x,y,z)=>{const p=pr(x,y,z);
        return [view.x+k*(f.ox+f.s*p[0]), view.y+k*(f.oy-f.s*p[1])];};
      const items=entries().map(en=>({rest:en.topo.rest,id:en.id}));
      const hit=pickMeshAt(items,mx,my,toScreen,14);
      if(hit){pinned=true;selId=hit.item.id;schedule();}}
    else if(type==="dblclick"){cam.rot[0]=0.5;cam.rot[1]=0.6;view.k=1;view.x=0;view.y=0;schedule();}
  },
  onWheel(e,v){e.preventDefault();applyWheelZoom(view,e,v.mesh.getBoundingClientRect());schedule();},
  onKey(e){
    const c=e.key.toLowerCase();
    if(c==="g")showLattice=!showLattice;
    else if(c==="m")showWire=!showWire;
    else if(c==="h"){showHealth=!showHealth;if(panel)panel.show(showHealth);}
    else if(c==="c"){const cb=document.querySelector("#cutplanes");if(cb){cb.checked=!cb.checked;}}
    else if(c==="o")showOthers=!showOthers;
    else if(c==="[")return cycle(-1);
    else if(c==="]")return cycle(1);
    else return;
    schedule();}
};
export default mode;
