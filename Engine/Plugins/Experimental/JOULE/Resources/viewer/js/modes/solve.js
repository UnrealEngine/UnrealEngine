"use strict";
import {M, curFrames, loadFrameBin, schedule} from "../model.js";
import {settings} from "../core/ramps.js";
import {bbox2, fitView, makeView, applyWheelZoom} from "../core/math.js";
import {boundaryEdges} from "../core/metrics.js";
import {plateText} from "../core/draw2d.js";
import {resetProgramState2, resetProgramState3, resizeAndClear,
        buildGLFills, buildGLWire, uploadFills, ensureWireIndex, drawFillsAndWire} from "../core/gl.js";
import {readDisplay, triColorSource, UI} from "../components/colorsrc.js";
import {drawInset} from "../components/inset.js";
import {drawEnergy, renderReadout, syncPlayBtn, clampPlayhead, onKey as transportKey} from "../components/transport.js";
import {syncLog, drawTris, hoistColor, atlasColor} from "../components/timeline.js";
import {syncLanesChrome, drawLanes} from "../components/lanes.js";

const $=s=>document.querySelector(s);
let view=makeView();          // UV-pane zoom (k) + pan (x,y) in CSS px
let mpan=null;
let candMsg=null;             // banner when an inspected candidate has no renderable geometry of its own

function pickFrame(){
  let fr=null,tid=null,uv=null,vpe=null,Kb=null,Uc=null,sdpe=null,comb=null;
  candMsg=null;
  if(M.bigView&&M.bigView.kind==='atlas'&&M.atlas&&M.topo.atlas)
    return {fr:null,tid:"atlas",uv:M.atlas.uv,vpe:null,Kb:null,Uc:null,sdpe:null,comb:null};
  if(M.inspect&&M.inspect.cand!=null){
    const st=M.steps[M.inspect.step],c=st&&st.cands[M.inspect.cand];
    if(!c)return null;
    if(c.iters&&c.iters.length){fr=c.iters[Math.min(M.playhead,c.iters.length-1)];
      tid=fr.topo;uv=fr.uv;vpe=fr.vpe;Kb=fr.K;Uc=fr.U;sdpe=fr.sdpe;comb=fr.comb;}
    else{tid=c.topo;uv=c.uv;vpe=c.vpe;Kb=c.K;Uc=c.U;sdpe=c.sdpe;comb=c.comb;}
    // Always surface WHY a rejected candidate lost, even though its (failed) geometry renders regardless.
    if(!c.valid)candMsg="rejected: "+(c.reason||"?")+"  (showing the failed geometry)";
    // Only truly-missing geometry falls back to the base mesh (rare now that enterCandidate awaits the bin).
    if(!(tid!=null&&M.topo[tid]&&uv)){
      const bf=M.frames[M.frames.length-1];
      if(bf){tid=bf.topo;uv=bf.uv;vpe=bf.vpe;Kb=bf.K;Uc=bf.U;sdpe=bf.sdpe;comb=bf.comb;fr=bf;}
      candMsg=c.valid?"probe geometry loading…":("rejected: "+(c.reason||"?")+"  (no geometry — base mesh)");
    }}
  else{fr=M.frames[M.playhead];if(!fr)return null;
    tid=fr.topo;uv=fr.uv;vpe=fr.vpe;Kb=fr.K;Uc=fr.U;sdpe=fr.sdpe;comb=fr.comb;}
  return {fr,tid,uv,vpe,Kb,Uc,sdpe,comb};
}

function setLegend(colorBy,disp,resid,realF,blendF){
  const L=$("#leglbl"),lo=$("#leglo"),hi=$("#leghi"); if(!L)return;
  const auto=settings.autoScale;
  const note=s=>auto?("  auto (≤"+(s||0).toExponential(1)+")"):("  red≥"+settings.errThresh+"  (max "+(s||0).toExponential(1)+")");
  if(disp.voxel){L.textContent="voxel id (sample partition)";lo.textContent="";hi.textContent="";}
  else if(colorBy==="uvgrad"){L.textContent="uvgrad = UV-diam / 3D-diam per voxel"+(resid?"  (max "+(resid.scale||0).toFixed(2)+")":"");
    lo.textContent="1 (isometric)";hi.textContent="stretched";}
  else if(colorBy==="density"){L.textContent="UV density = (UV area / 3D area) ÷ chart mean"+(resid?"  (±"+Math.pow(2,resid.scale).toFixed(1)+"×)":"");
    lo.textContent="compressed (blue)";hi.textContent="stretched (red) · white=1:1";}
  else if(colorBy==="uvcheck"){L.textContent="UV checker on 3D (inset) · cell size = density · cyan grid = UV lines · orange = seams";
    lo.textContent="dense=compressed";hi.textContent="large=stretched";}
  else if(colorBy==="wzero"){const n=resid?resid.val.reduce((a,v)=>a+(v>=resid.scale?1:0),0):0;
    L.textContent=(resid&&resid.streamed)?("w=0 set (streamed from solver) · "+n+" tris zeroed")
                                         :"w=0 set · (no solver set streamed — filter off?)";
    lo.textContent="kept";hi.textContent="zeroed";}
  else if(colorBy==="vol"){L.textContent="Vol · JOULE residual — REAL (streamed)"+(realF?note(realF.scale):"  (no data this frame)");
    lo.textContent="0 (ideal)";hi.textContent=auto?"high":"bad";}
  else if(colorBy==="sd"){L.textContent="SD · (SD−4)/4 excess — "+(realF?"REAL (streamed)":"client estimate (fallback)")+(realF?note(realF.scale):"");
    lo.textContent="isometric";hi.textContent="stretched";}
  else if(colorBy==="blend"){const s=realF||blendF;
    L.textContent="Combined · (1−K)·Vol + K·(SD−4)/4 — "+(realF?"REAL (streamed)":"client estimate (fallback)")+(s?note(s.scale):"");
    lo.textContent="ideal";hi.textContent=auto?"high":"bad";}
  else if(isResidName(colorBy)){const nm=colorBy==="ortho"?"⟂ orthogonality cos²(∇u,∇v)":colorBy.toUpperCase()+" rel. error";
    L.textContent=nm+(resid?note(resid.scale):"  (no data)");lo.textContent="0";hi.textContent=auto?"high":"bad";}
  else{L.textContent="blend (1-K)·JOULE + K·SD";lo.textContent="isometric";hi.textContent="stretched";}
}
function isResidName(c){return c!=="blend"&&c!=="vol"&&c!=="sd"&&c!=="uvgrad"&&c!=="wzero"&&c!=="density"&&c!=="uvcheck";}

function setBadge(fr){
  const b=$("#badge"); if(!b)return;
  b.innerHTML=(fr&&fr.nchart)?`<div class="k">SEVER candidate · <b>${fr.nchart}</b> sub-charts tiled side-by-side</div>`:"";
}

function setBigChrome(big,atlas){
  for(const sel of ["#insetbox",".legend"]){
    const el=document.querySelector(sel); if(el)el.style.display=big?"none":"";}
  for(const sel of ["#ribbon",".transport",".badge"]){
    const el=document.querySelector(sel); if(el)el.style.display=(big||atlas)?"none":"";}
}

function draw(v){
  clampPlayhead();
  syncLanesChrome();drawLanes();           // job lanes strip (multi-chart solves only)
  const FR=curFrames();
  loadFrameBin(FR[M.playhead]);          // lazily fetch the displayed frame's binary geometry
  const atlasView=!!(M.bigView&&M.bigView.kind==='atlas'&&M.atlas&&M.topo.atlas);
  const big=!!M.bigView&&!atlasView;
  setBigChrome(big,atlasView);

  // ---- final-view overrides: the log's flat full-canvas cards ----
  if(big&&v.glctx)resizeAndClear(v.glctx,v.mesh.width,v.mesh.height);   // no stale fills under a flat view
  if(big&&M.bigView.kind==='hoist'){const H=M.hoist[M.bigView.scope];
    if(H){v.clear();drawTris(v.mctx,v.w,v.h,H.uv,H.tris,t=>hoistColor(H,t));syncLog();renderReadout();return;}}
  if(big&&M.bigView.kind==='atlas'&&M.atlas){
    v.clear();drawTris(v.mctx,v.w,v.h,M.atlas.uv,M.atlas.tris,atlasColor);syncLog();renderReadout();return;}

  const p=pickFrame();
  const topo=p&&p.tid!=null?M.topo[p.tid]:null;
  if(!p||!topo||!p.uv){                  // geometry not loaded yet -> keep the last frame on screen (no clear)
    syncLog();drawInset();drawEnergy();renderReadout();return;}

  v.clear();                             // committed to drawing this frame; NOW retire the last one
  const mctx=v.mctx, dpr=v.dpr;
  const disp=readDisplay(), colorBy=disp.colorBy;
  setBadge(p.fr);
  mctx.translate(view.x,view.y); mctx.scale(view.k,view.k);   // zoom + pan (screen-space)
  const LW=w=>w/view.k;                                       // keep stroke widths ~constant on screen

  const F=topo.F, rest=topo.rest;
  const src=triColorSource({tid:p.tid,F,rest,uv:p.uv,U:p.Uc,vpe:p.vpe,sdpe:p.sdpe,comb:p.comb,K:p.Kb,disp});
  const uv=src.uv, resid=src.resid, blendF=src.blendF, realF=src.realF, fvox=src.fvox;
  setLegend(colorBy,disp,resid,realF,blendF);

  // air-mesh scaffold present for this frame? (the field overlay draws its own UVs, so never both)
  const fr=p.fr;
  const scaf=!disp.field&&disp.scaffold&&fr&&fr.atopo!=null&&M.topo[fr.atopo]&&fr.auv;
  let bb=bbox2(uv);
  if(scaf){const ab=bbox2(fr.auv);       // fit to include the scaffold extent
    bb=[Math.min(bb[0],ab[0]),Math.min(bb[1],ab[1]),Math.max(bb[2],ab[2]),Math.max(bb[3],ab[3])];}
  const {ox,oy,s}=fitView(bb,v.w,v.h,28,atlasView?28:58);   // 58 = the transport bar the fit stays clear of (hidden in the atlas view)
  const X=i=>ox+s*uv[2*i], Y=i=>oy-s*uv[2*i+1];

  const ctx=v.glctx;
  if(ctx){
    const gl=ctx.gl;
    resizeAndClear(ctx,v.mesh.width,v.mesh.height);
    resetProgramState3(ctx);                    // a 3D mode may have left DEPTH_TEST + sh/uv arrays on
    resetProgramState2(ctx);                    // useProgram(prog2), chk=0, alpha=1
    const k={tid:p.tid,uv,vpe:src.vpe,sdpe:src.sdpe,comb:src.comb,Kb:p.Kb,colorBy,
             voxel:disp.voxel,field:disp.field,autoScale:settings.autoScale,errThresh:settings.errThresh,
             rs:resid?resid.scale:0,bs:blendF?blendF.scale:0,rk:resid?resid.kind:null};
    const o=ctx.key;
    const changed=!o||o.tid!==k.tid||o.uv!==k.uv||o.vpe!==k.vpe||o.sdpe!==k.sdpe||o.comb!==k.comb||
      o.Kb!==k.Kb||o.colorBy!==k.colorBy||o.voxel!==k.voxel||o.field!==k.field||
      o.autoScale!==k.autoScale||o.errThresh!==k.errThresh||o.rs!==k.rs||o.bs!==k.bs||o.rk!==k.rk;
    if(changed){
      const nv=buildGLFills(F,rest,uv,fvox,resid,blendF,src.vpe,p.Kb,colorBy);
      if(ensureWireIndex(ctx,F.length/3))uploadFills(ctx,nv,null);   // wire = static edge index over the fill verts
      else uploadFills(ctx,nv,buildGLWire(F,uv));
      ctx.key=k;
    }
    const L=ctx.loc2;
    gl.uniform4f(L.fit,ox*dpr,oy*dpr,s*dpr,0);
    gl.uniform3f(L.vw,view.k,0,0);
    gl.uniform2f(L.vp,view.x*dpr,view.y*dpr);
    gl.uniform2f(L.res,ctx.canvas.width,ctx.canvas.height);
    drawFillsAndWire(ctx,{fillAlpha:1.0,wireAlpha:0.07,wireRGB:[0.71,0.78,0.86]});
  }

  // scaffold (air mesh) overlay — a distinct cool lattice around the chart (kept on 2d: air is small)
  if(scaf){const aF=M.topo[fr.atopo].F, auv=fr.auv;
    const AX=i=>ox+s*auv[2*i], AY=i=>oy-s*auv[2*i+1];
    mctx.fillStyle="rgba(58,166,255,.045)";mctx.strokeStyle="rgba(90,170,225,.42)";mctx.lineWidth=LW(.5);
    for(let t=0;t<aF.length;t+=3){const a=aF[t],b=aF[t+1],c=aF[t+2];
      mctx.beginPath();mctx.moveTo(AX(a),AY(a));mctx.lineTo(AX(b),AY(b));mctx.lineTo(AX(c),AY(c));
      mctx.closePath();mctx.fill();mctx.stroke();}}

  const be=boundaryEdges(F);
  mctx.lineWidth=LW(1.6);mctx.strokeStyle="rgba(255,230,200,.85)";mctx.beginPath();
  for(let i=0;i<be.length;i+=2){mctx.moveTo(X(be[i]),Y(be[i]));mctx.lineTo(X(be[i+1]),Y(be[i+1]));}
  mctx.stroke();

  if(M.inspect&&M.inspect.cand==null){
    const st=M.steps[M.inspect.step]; const sel=st?st.selected:-1;
    const drawSeam=(seam,style,w)=>{if(!seam||!seam.length)return;
      mctx.lineWidth=LW(w);mctx.strokeStyle=style;mctx.beginPath();
      for(let i=0;i<seam.length;i+=4){mctx.moveTo(ox+s*seam[i],oy-s*seam[i+1]);mctx.lineTo(ox+s*seam[i+2],oy-s*seam[i+3]);}
      mctx.stroke();};
    (st?st.cands:[]).forEach((c,i)=>{if(!c||i===sel||!c.valid)return;drawSeam(c.seam,"rgba(120,135,150,.45)",1);});
    (st?st.cands:[]).forEach((c,i)=>{if(!c||i===sel||c.valid)return;drawSeam(c.seam,"rgba(255,90,60,.25)",1);});
    if(sel>=0&&st.cands[sel])drawSeam(st.cands[sel].seam,UI.cool,3);
  } else if(M.inspect&&M.inspect.cand!=null){
    const c=M.steps[M.inspect.step].cands[M.inspect.cand];
    if(c&&c.seam&&c.seam.length){mctx.lineWidth=LW(3);mctx.strokeStyle=c.valid?UI.cool:UI.hot;mctx.beginPath();
      for(let i=0;i<c.seam.length;i+=4){mctx.moveTo(ox+s*c.seam[i],oy-s*c.seam[i+1]);mctx.lineTo(ox+s*c.seam[i+2],oy-s*c.seam[i+3]);}
      mctx.stroke();}
  }

  // reason banner (screen space, so pan/zoom doesn't carry it off)
  if(candMsg){mctx.setTransform(dpr,0,0,dpr,0,0);plateText(mctx,candMsg,10,10);}

  drawInset();
  drawEnergy();
  renderReadout();
  syncLog();
}

export const mode={
  id:"solve", label:"solve loop",
  icon:`<svg viewBox="0 0 24 24"><path d="M4 17c3-9 6-9 8-4.5S17 20 20 11"/><circle cx="4" cy="17" r="1.6"/>
        <circle cx="20" cy="11" r="1.6"/></svg>`,
  chrome:{lanes:1,ribbon:1,transport:1,right:1,inset:1,legend:1,badge:1,panel:null},
  // the first iter frame on any lane, or the first step, is enough to draw something
  avail:m=>m.lanes.some(l=>l.frames.length>0)||m.steps.length>0,
  enter(){schedule();},
  exit(){M.playing=false;syncPlayBtn();setBigChrome(false);syncLanesChrome(false);},
  draw,
  onPointer(type,e,v){
    if(type==="down"){mpan=[e.clientX,e.clientY];v.mesh.setPointerCapture(e.pointerId);v.mesh.style.cursor="grabbing";return;}
    if(type==="move"){if(!mpan)return;view.x+=e.clientX-mpan[0];view.y+=e.clientY-mpan[1];mpan=[e.clientX,e.clientY];schedule();return;}
    if(type==="up"||type==="cancel"){mpan=null;v.mesh.style.cursor="grab";return;}
    if(type==="dblclick"){view=makeView();schedule();}                       // reset pan+zoom
  },
  onWheel(e,v){e.preventDefault();
    applyWheelZoom(view,e,v.mesh.getBoundingClientRect());schedule();},
  onKey(e){
    if(e.key==="Escape"){if(M.inspect){M.inspect=null;M.logDirty=true;schedule();}return;}
    transportKey(e);
  }
};
export default mode;
