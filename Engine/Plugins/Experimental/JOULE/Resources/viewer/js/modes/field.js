"use strict";

import {boundaryEdges} from "../core/metrics.js";
import {resizeAndClear} from "../core/gl.js";
import {derive} from "../core/derived.js";
import {drawVoxels, drawDepthLegend, depthHistogram} from "../components/voxelview.js";
import {createMeshPanel, drawHealthOverlays} from "../components/meshview.js";
import {createOrbitPane} from "../components/pane.js";
import {createChipStrip} from "../components/panel.js";
import {centerLabel, hairline} from "../core/draw2d.js";

const NUM=new Intl.NumberFormat("en-US");
const GHOST_TRI_CAP=200000;          // wire past this is solid noise
const WIRE_TRI_CAP=150000;

// ---------- mode-local view state (a mode owns its pane; nothing global does) ----------
let ctx=null;                        // {store, session, shell}, handed in at init
const pane=createOrbitPane({pitch:0.5,yaw:0.6});
let showLattice=true, showWire=true, showHealth=true, showOthers=true;
let panel=null;
let selId=null, pinned=false;        // pinned = the user picked a component (chip or click); else follow latest
let chips=null;

function entries(store){
  const chartOf={}; for(const c of store.charts){chartOf[c.topo]="chart "+c.i;}
  const fits=[];
  for(const id of Object.keys(store.field)){
    const fld=store.field[id], topo=store.topo[id];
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
      latest:fld===store.lastField});}
  for(const c of store.charts){
    if(seen.has(String(c.topo)))continue;
    const topo=store.topo[c.topo];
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
function pick(store){
  const es=entries(store);
  if(!es.length)return null;
  if(pinned&&selId!=null){const hit=es.find(e=>String(e.id)===String(selId));if(hit)return hit;}
  return es.find(e=>e.latest)||es[es.length-1];
}

function meshBB(topo){ return derive(topo,"bbox",[topo.rest],()=>{
  const p=topo.rest;
  let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  for(let i=0;i<p.length;i+=3)for(let d=0;d<3;d++){const c=p[i+d];if(c<mn[d])mn[d]=c;if(c>mx[d])mx[d]=c;}
  if(mn[0]>mx[0]){mn=[0,0,0];mx=[0,0,0];}
  return [mn[0],mn[1],mn[2],mx[0],mx[1],mx[2]];});
}
function leavesBB(fld){
  const leaves=fld&&fld.leaves||null;
  if(!leaves||!leaves.length)return null;
  return derive(fld,"leavesBB",[leaves],()=>{
  let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  for(const L of leaves){if(!L)continue;
    for(let d=0;d<3;d++){if(L[d]<mn[d])mn[d]=L[d];if(L[3+d]>mx[d])mx[d]=L[3+d];}}
  return mn[0]>mx[0]?null:[mn[0],mn[1],mn[2],mx[0],mx[1],mx[2]];});
}
// Ghosts on: radius grows over the other components; the pivot stays on the SELECTED one.
function fitBall(es,selE,includeLeaves,includeOthers){
  const extra=[];
  if(includeLeaves)extra.push(leavesBB(selE.fld));
  if(includeOthers)for(const e of es){if(e!==selE)extra.push(meshBB(e.topo));}
  return pane.ball(meshBB(selE.topo),extra);
}

// ---------- the health panel (created on first entry, never on module load) ----------
function ensurePanel(){
  if(panel)return panel;
  panel=createMeshPanel({host:ctx.shell.stage,title:"mesh health",onChange:()=>ctx.shell.schedule()});
  return panel;
}

// ---------- component selector (same chip strip as genus) ----------
function ensureChips(){ if(!chips)chips=createChipStrip(ctx.shell.stage); return chips; }
function buildChips(es,cur){
  if(!chips)return;
  const list=[{label:"auto",title:"follow the most recent lattice fit",on:!pinned,onClick:()=>{pinned=false;ctx.shell.schedule();}}];
  for(const e of es)list.push({label:e.label+(e.fld?"":" (no field)")+(e.latest?" ●":""),title:e.title||"",
    on:!!(cur&&String(cur.id)===String(e.id)&&pinned),onClick:()=>{pinned=true;selId=e.id;ctx.shell.schedule();}});
  chips.rebuild(list,2);   // strip only when there is a choice: auto + two or more components
}
function cycle(dir){
  const es=entries(ctx.store);if(es.length<2)return;
  const cur=pick(ctx.store);let i=es.findIndex(e=>String(e.id)===String(cur.id));
  i=(i+dir+es.length)%es.length;
  pinned=true;selId=es[i].id;ctx.shell.schedule();
}

// ---------- chrome legend: the shared turbo ramp means DEPTH while this mode owns it ----------
function setLegend(hist){
  ctx.shell.setLegend("voxel lattice depth",hist?("depth "+hist.dmin):"coarse",hist?("depth "+hist.dmax):"fine");
}

export const mode={
  id:"field", label:"field",
  icon:`<svg viewBox="0 0 24 24"><rect x="3" y="3" width="18" height="18" rx="1"/>
        <path d="M9 3v18M15 3v18M3 9h18M3 15h18"/></svg>`,
  chrome:{ribbon:false,transport:false,right:false,inset:false,legend:true,panel:null},
  avail:st=>Object.keys(st.field).length>0,
  init(c){ctx=c;},

  enter(){ ensurePanel().show(showHealth); ensureChips(); setLegend(null); },
  exit(){ if(panel)panel.show(false); if(chips)chips.show(false); },

  draw(v){
    const {store,shell}=ctx;
    const mctx=v.mctx;
    v.clear();                                                   // full-redraw mode: always draws something
    if(v.glctx)resizeAndClear(v.glctx,v.w*v.dpr,v.h*v.dpr);      // FIELD is 2d-only; don't leave another mode's GL on screen
    const es=entries(store);
    const sel=pick(store);
    if(!sel){centerLabel(mctx,"waiting for a field event",v.w,v.h);return;}
    buildChips(es,sel);
    const {id,fld,topo}=sel;
    const F=topo.F, rest=topo.rest;
    const label=sel.label;

    ensurePanel().setMesh(topo,label+(F?" · "+NUM.format(F.length/3)+"F":""));
    panel.show(showHealth);

    const fb=fitBall(es,sel,showLattice,showOthers&&es.length>1);
    const {ox,oy,s,k,pr,sig,PC}=pane.frame(v,fb,String(id)+"|"+es.length);

    mctx.save();
    pane.transform(mctx);
    mctx.lineJoin="round";mctx.lineCap="round";

    // ---- the lattice, behind the surface (it is the volume the surface sits in) ----
    let stats=null;
    if(showLattice&&fld){
      const cutsOn=shell.readDisplay().cutplanes;   // shared display-menu toggle
      stats=drawVoxels(v,pane.cam,fld,{ox,oy,s,k,topo,alpha:0.62,lineWidth:hairline(0.7,1,v.dpr),cuts:cutsOn,
        sig,cache:derive(fld,"dvc",[],()=>({}))});}

    // ---- the OTHER components, ghosted for context (capped: they are orientation, not the subject) ----
    if(showOthers&&es.length>1){
      let gc=PC.ghost;
      if(!gc){
        const G=new Path2D();let gtris=0;
        for(const e of es){
          if(String(e.id)===String(id))continue;
          const gf=e.topo.F,gr=e.topo.rest;if(!gf)continue;
          const nT=gf.length/3;
          if(gtris+nT>GHOST_TRI_CAP){gtris=-1;break;}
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
          const gb=pane.ball(meshBB(e.topo)),p0=pr(gb.c[0],gb.c[1],gb.c[2]);
          mctx.strokeStyle="rgba(107,120,134,.35)";mctx.lineWidth=1/k;
          mctx.beginPath();mctx.arc(ox+s*p0[0],oy-s*p0[1],s*gb.R,0,6.29);mctx.stroke();}}}

    // ---- rest surface: faint wireframe, boundary edges emphasized ----
    if(F&&F.length){
      const nT=F.length/3;
      if(showWire&&nT<=WIRE_TRI_CAP){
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
    if(showHealth)drawHealthOverlays(v,pane.cam,topo,panel.state,{ox,oy,s,k});
    mctx.restore();

    // ---- screen-space chrome (outside the pan/zoom transform) ----
    const hist=fld?depthHistogram(fld):null;
    setLegend(hist);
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
    mctx.fillText(bits.join("  ·  "),12,v.h-12);
  },

  onPointer(type,e,v){
    const r=pane.onPointer(type,e,v);
    if(r&&r.pick){   // a true CLICK selects the component under the cursor (same interaction as genus mode)
      const items=entries(ctx.store).map(en=>({rest:en.topo.rest,id:en.id}));
      const hit=pane.pickMesh(items,r.mx,r.my,14);
      if(hit){pinned=true;selId=hit.item.id;ctx.shell.schedule();}}
    else if(r)ctx.shell.schedule();
  },
  onWheel(e,v){pane.onWheel(e,v);ctx.shell.schedule();},
  onKey(e){
    const c=e.key.toLowerCase();
    if(c==="g")showLattice=!showLattice;
    else if(c==="m")showWire=!showWire;
    else if(c==="h"){showHealth=!showHealth;if(panel)panel.show(showHealth);}
    else if(c==="c")ctx.shell.toggleDisplay("#cutplanes");
    else if(c==="o")showOthers=!showOthers;
    else if(c==="[")return cycle(-1);
    else if(c==="]")return cycle(1);
    else return;
    ctx.shell.schedule();}
};
export default mode;
