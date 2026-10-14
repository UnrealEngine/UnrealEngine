"use strict";
import {settings} from "../core/ramps.js";
import {bbox2, fitView, makeView, applyWheelZoom} from "../core/math.js";
import {boundaryEdges} from "../core/metrics.js";
import {plateText} from "../core/draw2d.js";
import {resetProgramState2, resetProgramState3, resizeAndClear,
        buildGLFills, buildGLWire, uploadFills, ensureWireIndex, drawFillsAndWire} from "../core/gl.js";
import {curFrames, curField} from "../model/session.js";
import {request as requestPayload} from "../stream/payload.js";
import {triColorSource, fillColorAt, sameFill, UI} from "../components/colorsrc.js";
import {pickFrame, fillKey} from "../components/framesource.js";
import {drawTris, hoistColor, atlasColor} from "../components/timeline.js";

let ctx=null;                 // {store, session, shell, inset, transport, timeline, lanesStrip}, handed in at init
let view=makeView();          // UV-pane zoom (k) + pan (x,y) in CSS px
let mpan=null;

function setLegend(shell,colorBy,disp,resid,realF,blendF){
  const auto=settings.autoScale;
  const note=s=>auto?("  auto (≤"+(s||0).toExponential(1)+")"):("  red≥"+settings.errThresh+"  (max "+(s||0).toExponential(1)+")");
  if(disp.voxel)shell.setLegend("voxel id (sample partition)","","");
  else if(colorBy==="uvgrad")shell.setLegend("uvgrad = UV-diam / 3D-diam per voxel"+(resid?"  (max "+(resid.scale||0).toFixed(2)+")":""),
    "1 (isometric)","stretched");
  else if(colorBy==="density")shell.setLegend("UV density = (UV area / 3D area) \u00f7 chart mean"
    +(resid?"  (\u00b1"+Math.pow(2,resid.scale).toFixed(1)+"\u00d7)":""),
    "compressed (blue)","stretched (red) · white=1:1");
  else if(colorBy==="uvcheck")shell.setLegend("UV checker on 3D (inset) · cell size = density · cyan grid = UV lines · orange = seams",
    "dense=compressed","large=stretched");
  else if(colorBy==="vol")shell.setLegend("Vol · JOULE residual — REAL (streamed)"+(realF?note(realF.scale):"  (no data this frame)"),
    "0 (ideal)",auto?"high":"bad");
  else if(colorBy==="sd")shell.setLegend("SD · (SD−4)/4 excess — "+(realF?"REAL (streamed)":"client estimate (fallback)")
    +(realF?note(realF.scale):""),
    "isometric","stretched");
  else if(colorBy==="blend"){const s=realF||blendF;
    shell.setLegend("Combined · (1−K)·Vol + K·(SD−4)/4 — "+(realF?"REAL (streamed)":"client estimate (fallback)")+(s?note(s.scale):""),
      "ideal",auto?"high":"bad");}
  else if(isResidName(colorBy)){const nm=colorBy==="ortho"?"⟂ orthogonality cos²(∇u,∇v)":colorBy.toUpperCase()+" rel. error";
    shell.setLegend(nm+(resid?note(resid.scale):"  (no data)"),"0",auto?"high":"bad");}
  else shell.setLegend("blend (1-K)·JOULE + K·SD","isometric","stretched");
}
function isResidName(c){return c!=="blend"&&c!=="vol"&&c!=="sd"&&c!=="uvgrad"&&c!=="density"&&c!=="uvcheck";}

function badgeHtml(fr){
  return (fr&&fr.nchart)?`<div class="k">SEVER candidate · <b>${fr.nchart}</b> sub-charts tiled side-by-side</div>`:"";
}

function atlasBig(store,session){return !!(session.bigView&&session.bigView.kind==='atlas'&&store.atlas&&store.topo.atlas);}

function draw(v,structural){
  const {store,session,shell,inset,transport,timeline,lanesStrip}=ctx;
  transport.clampPlayhead();
  lanesStrip.syncLanesChrome();lanesStrip.drawLanes();   // job lanes strip (multi-chart solves only)
  const FR=curFrames(store,session);
  requestPayload(FR[session.playhead],"frame");          // lazily fetch the displayed frame's binary geometry
  const atlasView=atlasBig(store,session);
  const big=!!session.bigView&&!atlasView;

  // ---- final-view overrides: the log's flat full-canvas cards ----
  if(big&&v.glctx)resizeAndClear(v.glctx,v.mesh.width,v.mesh.height);   // no stale fills under a flat view
  if(big&&session.bigView.kind==='hoist'){const H=store.hoist[session.bigView.scope];
    if(H){v.clear();drawTris(v.mctx,v.w,v.h,H.uv,H.tris,t=>hoistColor(H,t));timeline.syncLog(structural);transport.renderReadout();return;}}
  if(big&&session.bigView.kind==='atlas'&&store.atlas){
    v.clear();drawTris(v.mctx,v.w,v.h,store.atlas.uv,store.atlas.tris,t=>atlasColor(store.atlas,t));
    timeline.syncLog(structural);transport.renderReadout();return;}

  const p=pickFrame(store,session,{fallback:true});
  const topo=p&&p.tid!=null?store.topo[p.tid]:null;
  if(!p||!topo||!p.uv){                  // geometry not loaded yet -> keep the last frame on screen (no clear)
    timeline.syncLog(structural);inset.drawInset();transport.drawEnergy();transport.renderReadout();return;}

  v.clear();                             // committed to drawing this frame; NOW retire the last one
  const mctx=v.mctx, dpr=v.dpr;
  const disp=shell.readDisplay(), colorBy=disp.colorBy;
  shell.setBadge(badgeHtml(p.fr));
  mctx.translate(view.x,view.y); mctx.scale(view.k,view.k);   // zoom + pan (screen-space)
  const LW=w=>w/view.k;                                       // keep stroke widths ~constant on screen

  const F=topo.F, rest=topo.rest;
  const fld=curField(store,session,p.tid);   // the snapshot behind THIS frame, not the latest
  const src=triColorSource({tid:p.tid,fld,topo,F,rest,uv:p.uv,U:p.Uc,vpe:p.vpe,sdpe:p.sdpe,comb:p.comb,K:p.Kb,disp,
    dim:!!(store.meta&&store.meta.dim)});
  const uv=src.uv, resid=src.resid, blendF=src.blendF, realF=src.realF;
  setLegend(shell,colorBy,disp,resid,realF,blendF);

  // air-mesh scaffold present for this frame? (the field overlay draws its own UVs, so never both)
  const fr=p.fr;
  const scaf=!disp.field&&disp.scaffold&&fr&&fr.atopo!=null&&store.topo[fr.atopo]&&fr.auv;
  let bb=bbox2(uv);
  if(scaf){const ab=bbox2(fr.auv);       // fit to include the scaffold extent
    bb=[Math.min(bb[0],ab[0]),Math.min(bb[1],ab[1]),Math.max(bb[2],ab[2]),Math.max(bb[3],ab[3])];}
  const {ox,oy,s}=fitView(bb,v.w,v.h,28,atlasView?28:58);   // 58 = the transport bar the fit stays clear of (hidden in the atlas view)
  const X=i=>ox+s*uv[2*i], Y=i=>oy-s*uv[2*i+1];

  const g=v.glctx;
  if(g){
    const gl=g.gl;
    resizeAndClear(g,v.mesh.width,v.mesh.height);
    resetProgramState3(g);                    // a 3D mode may have left DEPTH_TEST + sh/uv arrays on
    resetProgramState2(g);                    // useProgram(prog2), chk=0, alpha=1
    const k=fillKey(p,src,disp,settings);
    if(!sameFill(g.key,k)){
      const nv=buildGLFills(F,uv,fillColorAt(src,F,rest,uv,p.Kb,colorBy));
      if(ensureWireIndex(g,F.length/3))uploadFills(g,nv,null);   // wire = static edge index over the fill verts
      else uploadFills(g,nv,buildGLWire(F,uv));
      g.key=k;
    }
    const L=g.loc2;
    gl.uniform4f(L.fit,ox*dpr,oy*dpr,s*dpr,0);
    gl.uniform3f(L.vw,view.k,0,0);
    gl.uniform2f(L.vp,view.x*dpr,view.y*dpr);
    gl.uniform2f(L.res,g.canvas.width,g.canvas.height);
    drawFillsAndWire(g,{fillAlpha:1.0,wireAlpha:0.07,wireRGB:[0.71,0.78,0.86]});
  }

  // scaffold (air mesh) overlay — a distinct cool lattice around the chart (kept on 2d: air is small)
  if(scaf){const aF=store.topo[fr.atopo].F, auv=fr.auv;
    const AX=i=>ox+s*auv[2*i], AY=i=>oy-s*auv[2*i+1];
    mctx.fillStyle="rgba(58,166,255,.045)";mctx.strokeStyle="rgba(90,170,225,.42)";mctx.lineWidth=LW(.5);
    for(let t=0;t<aF.length;t+=3){const a=aF[t],b=aF[t+1],c=aF[t+2];
      mctx.beginPath();mctx.moveTo(AX(a),AY(a));mctx.lineTo(AX(b),AY(b));mctx.lineTo(AX(c),AY(c));
      mctx.closePath();mctx.fill();mctx.stroke();}}

  const be=boundaryEdges(F);
  mctx.lineWidth=LW(1.6);mctx.strokeStyle="rgba(255,230,200,.85)";mctx.beginPath();
  for(let i=0;i<be.length;i+=2){mctx.moveTo(X(be[i]),Y(be[i]));mctx.lineTo(X(be[i+1]),Y(be[i+1]));}
  mctx.stroke();

  if(session.inspect&&session.inspect.cand==null){
    const st=store.steps[session.inspect.step]; const sel=st?st.selected:-1;
    const drawSeam=(seam,style,w)=>{if(!seam||!seam.length)return;
      mctx.lineWidth=LW(w);mctx.strokeStyle=style;mctx.beginPath();
      for(let i=0;i<seam.length;i+=4){mctx.moveTo(ox+s*seam[i],oy-s*seam[i+1]);mctx.lineTo(ox+s*seam[i+2],oy-s*seam[i+3]);}
      mctx.stroke();};
    (st?st.cands:[]).forEach((c,i)=>{if(!c||i===sel||!c.valid)return;drawSeam(c.seam,"rgba(120,135,150,.45)",1);});
    (st?st.cands:[]).forEach((c,i)=>{if(!c||i===sel||c.valid)return;drawSeam(c.seam,"rgba(255,90,60,.25)",1);});
    if(sel>=0&&st.cands[sel])drawSeam(st.cands[sel].seam,UI.cool,3);
  } else if(session.inspect&&session.inspect.cand!=null){
    const c=store.steps[session.inspect.step].cands[session.inspect.cand];
    if(c&&c.seam&&c.seam.length){mctx.lineWidth=LW(3);mctx.strokeStyle=c.valid?UI.cool:UI.hot;mctx.beginPath();
      for(let i=0;i<c.seam.length;i+=4){mctx.moveTo(ox+s*c.seam[i],oy-s*c.seam[i+1]);mctx.lineTo(ox+s*c.seam[i+2],oy-s*c.seam[i+3]);}
      mctx.stroke();}
  }

  // reason banner (screen space, so pan/zoom doesn't carry it off)
  if(p.candMsg){mctx.setTransform(dpr,0,0,dpr,0,0);plateText(mctx,p.candMsg,10,10);}

  inset.drawInset();
  transport.drawEnergy();
  transport.renderReadout();
  timeline.syncLog(structural);
}

export const mode={
  id:"solve", label:"solve loop",
  icon:`<svg viewBox="0 0 24 24"><path d="M4 17c3-9 6-9 8-4.5S17 20 20 11"/><circle cx="4" cy="17" r="1.6"/>
        <circle cx="20" cy="11" r="1.6"/></svg>`,
  // the big-view cards hide the chrome they replace: hoist = everything but the log, atlas = keeps the inset and legend
  chrome(v){const atlas=atlasBig(v.store,v.session), big=!!v.session.bigView&&!atlas;
    return {lanes:1,ribbon:!(big||atlas),transport:!(big||atlas),right:1,inset:!big,legend:!big,badge:!(big||atlas),panel:null};},
  // the first iter frame on any lane, or the first step, is enough to draw something
  avail:st=>st.lanes.some(l=>l.frames.length>0)||st.steps.length>0,
  init(c){ctx=c;},
  enter(){ctx.shell.schedule();},
  exit(){ctx.session.playing=false;ctx.transport.syncPlayBtn();},
  draw,
  onPointer(type,e,v){
    if(type==="down"){mpan=[e.clientX,e.clientY];v.mesh.setPointerCapture(e.pointerId);v.mesh.style.cursor="grabbing";return;}
    if(type==="move"){if(!mpan)return;view.x+=e.clientX-mpan[0];view.y+=e.clientY-mpan[1];mpan=[e.clientX,e.clientY];ctx.shell.schedule();return;}
    if(type==="up"||type==="cancel"){mpan=null;v.mesh.style.cursor="grab";return;}
    if(type==="dblclick"){view=makeView();ctx.shell.schedule();}                       // reset pan+zoom
  },
  onWheel(e,v){e.preventDefault();
    applyWheelZoom(view,e,v.mesh.getBoundingClientRect());ctx.shell.schedule();},
  onKey(e){
    if(e.key==="Escape"){if(ctx.session.inspect){ctx.session.inspect=null;ctx.shell.dirty();ctx.shell.schedule();}return;}
    ctx.transport.onKey(e);
  }
};
export default mode;
