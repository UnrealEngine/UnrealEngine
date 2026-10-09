"use strict";
import {M, curField} from "../model.js";
import {makeCamera, centroid3} from "../core/math.js";
import {initGL, initGL3} from "../core/gl.js";
import {voxColorRGB, errColorRGB} from "../core/ramps.js";
import {residRGB, triColorRGB, sdTri, boundaryEdges, settings} from "../core/metrics.js";
import {readDisplay, triColorSource} from "./colorsrc.js";
import {voxGridSegs} from "./voxelview.js";

const $=s=>document.querySelector(s);
const insC=$("#inset"), ictx=insC&&insC.getContext("2d"), insGLC=$("#insetgl");
const insBox=$("#insetbox"), insGrip=$("#insetgrip"), insZoomBtn=$("#insetzoom");

const cam=makeCamera(.5,.6);        // THE camera (was the inset's own rot[]+proj3 copy)
let drag=null, moved=0, insSize=150, insSaved=150, insMax=false;
let insView={k:1,x:0,y:0};          // zoom (k) + pan (x,y) in CSS px, ON TOP of the cached rest fit
let insPan=false;                   // this drag pans (shift/middle) instead of rotating

let ictxGL;                         // the inset's OWN gl context; undefined = untried, null = unavailable
let iUVBuf=null, iKey=null;
let _iPos=null,_iCol=null,_iUV=null;
function _grow(a,n){return (a&&a.length>=n)?a:new Float32Array(n);}

let _insCache=null;   // {sig,P,o,sc,zmn,zmx}
let _pivMemo=null;
function pivotOf(rest){if(_pivMemo&&_pivMemo.rest===rest)return _pivMemo.p;
  const p=centroid3(rest);_pivMemo={rest,p};return p;}

function initInsetGL(){
  if(ictxGL!==undefined)return ictxGL;
  const ctx=insGLC?initGL(insGLC):null; if(!ctx){ictxGL=null;return null;}
  if(!initGL3(ctx)){ictxGL=null;return null;}
  const gl=ctx.gl;
  gl.enable(gl.DEPTH_TEST);gl.depthFunc(gl.LEQUAL);   // the inset's faceting IS the depth test
  iUVBuf=gl.createBuffer();                            // prog3's per-vertex atlas UV (checker mode)
  ictxGL=ctx;return ctx;}

export function insetSize(){return insSize;}
export function setInset(px){
  const st=$(".stage"); const r=st?st.getBoundingClientRect():{width:600,height:400}, prev=insSize;
  insSize=Math.max(110, Math.min(px, Math.max(110, Math.min(r.width-24, r.height-64))));
  const g=insSize/prev; insView.x*=g; insView.y*=g;
  insBox.style.width=insBox.style.height=insSize+"px"; drawInset();}
export function maxInset(){
  if(insMax){insMax=false;setInset(insSaved);}
  else{insMax=true;insSaved=insSize;setInset(1e9);}}   // setInset clamps to the stage
function syncInsZoom(){const off=insView.k!==1||insView.x!==0||insView.y!==0;
  insZoomBtn.style.display=off?"block":"none";
  insZoomBtn.textContent=insView.k.toFixed(insView.k<10?2:1)+"×";}

// ---- widget input (own canvases, own repaint) ---------------------------------------------------
if(insBox){
  insBox.addEventListener("wheel",e=>{e.preventDefault();
    const r=insBox.getBoundingClientRect(),mx=e.clientX-r.left,my=e.clientY-r.top;
    const nk=Math.max(0.25,Math.min(40,insView.k*Math.exp(-e.deltaY*0.0015))),ef=nk/insView.k;
    insView.x=mx-ef*(mx-insView.x);insView.y=my-ef*(my-insView.y);insView.k=nk;drawInset();},{passive:false});
  // the zoom readout doubles as the reset-to-fit control (hidden while the view IS the fit)
  insZoomBtn.onclick=e=>{e.stopPropagation();insView={k:1,x:0,y:0};drawInset();};
  // left-drag rotates; MIDDLE-drag (or shift-drag) pans. A near-stationary LEFT press is a click -> maximize.
  insBox.addEventListener("pointerdown",e=>{if(e.target===insGrip||e.target===insZoomBtn)return;
    if(e.button===1)e.preventDefault();                            // kill the middle-click autoscroll default
    drag=[e.clientX,e.clientY];moved=0;insPan=e.button===1||e.shiftKey;insBox.setPointerCapture(e.pointerId);});
  insBox.addEventListener("pointermove",e=>{if(!drag)return;
    moved+=Math.abs(e.clientX-drag[0])+Math.abs(e.clientY-drag[1]);
    if(insPan){insView.x+=e.clientX-drag[0];insView.y+=e.clientY-drag[1];}
    else cam.orbit(e.clientX-drag[0], e.clientY-drag[1]);
    drag=[e.clientX,e.clientY];drawInset();});
  insBox.addEventListener("pointerup",e=>{const wasDrag=drag&&moved>6;drag=null;insPan=false;
    if(!wasDrag&&e.button===0&&e.target!==insGrip&&e.target!==insZoomBtn)maxInset();});   // middle-click must NOT maximize
  insBox.addEventListener("auxclick",e=>{if(e.button===1)e.preventDefault();});
  // drag the bottom-left grip to resize (anchored top-right, so left/down grows it)
  let rsz=null;
  insGrip.addEventListener("pointerdown",e=>{e.stopPropagation();rsz=[e.clientX,e.clientY,insSize];
    insGrip.setPointerCapture(e.pointerId);});
  insGrip.addEventListener("pointermove",e=>{if(!rsz)return;insMax=false;
    setInset(rsz[2]+Math.max(rsz[0]-e.clientX,e.clientY-rsz[1]));insSaved=insSize;});
  insGrip.addEventListener("pointerup",()=>rsz=null);
}

function pickFrame(){
  let tid=null,uv=null,vpe=null,Kb=null,Uc=null,sdpe=null,comb=null;
  if(M.bigView&&M.bigView.kind==='atlas'&&M.atlas&&M.topo.atlas)
    return {tid:"atlas",uv:M.atlas.uv,vpe:null,Kb:null,Uc:null,sdpe:null,comb:null};
  if(M.inspect&&M.inspect.cand!=null){
    const st=M.steps[M.inspect.step],c=st&&st.cands[M.inspect.cand];
    if(c&&c.iters&&c.iters.length){const fr=c.iters[Math.min(M.playhead,c.iters.length-1)];
      tid=fr.topo;uv=fr.uv;vpe=fr.vpe;Kb=fr.K;Uc=fr.U;sdpe=fr.sdpe;comb=fr.comb;}
    else if(c){tid=c.topo;uv=c.uv;vpe=c.vpe;Kb=c.K;Uc=c.U;sdpe=c.sdpe;comb=c.comb;}}
  else{const fr=M.frames[M.playhead];
    if(fr){tid=fr.topo;uv=fr.uv;vpe=fr.vpe;Kb=fr.K;Uc=fr.U;sdpe=fr.sdpe;comb=fr.comb;}}
  return {tid,uv,vpe,Kb,Uc,sdpe,comb};}

export function drawInset(){
  if(!insC)return;
  const dpr=devicePixelRatio||1, S=insSize;
  syncInsZoom();
  // the cut-path legend is only meaningful while a probe candidate is inspected -- it annotates THIS overlay
  const candMode=!!(M.inspect&&M.inspect.cand!=null);
  {const lg=$("#cutlegend"); if(lg)lg.style.display=candMode?"block":"none";}
  insC.width=S*dpr;insC.height=S*dpr;ictx.setTransform(dpr,0,0,dpr,0,0);ictx.clearRect(0,0,S,S);
  const ctx=initInsetGL(), gl=ctx&&ctx.gl;
  if(gl){insGLC.width=S*dpr;insGLC.height=S*dpr;gl.viewport(0,0,insGLC.width,insGLC.height);
    gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);}

  const fr=pickFrame(), tid=fr.tid;
  const topo=tid!=null?M.topo[tid]:null;
  if(!topo)return;
  const rest=topo.rest,F=topo.F;
  const d=readDisplay();
  const src=triColorSource({tid,F,rest,uv:fr.uv,U:fr.Uc,vpe:fr.vpe,sdpe:fr.sdpe,comb:fr.comb,K:fr.Kb,disp:d});
  const uv=src.uv, vpe=src.vpe, resid=src.resid, blendF=src.blendF, fvox=src.fvox;

  // ---- cached rest projection (P + fit + depth range), keyed (tid, rotation, size) ----
  const insSig=tid+"|"+cam.rot[0]+"|"+cam.rot[1]+"|"+S;
  cam.setPivot(pivotOf(rest));
  let P,o,sc,zmn,zmx;
  if(_insCache&&_insCache.sig===insSig){P=_insCache.P;o=_insCache.o;sc=_insCache.sc;zmn=_insCache.zmn;zmx=_insCache.zmx;}
  else{
    const n=rest.length/3;P=[];let mn=1e30,mx=-1e30,zn=1e30,zx=-1e30;
    for(let i=0;i<n;i++){const p=cam.project(rest[3*i],rest[3*i+1],rest[3*i+2]);P.push(p);
      for(const cc of [p[0],p[1]]){if(cc<mn)mn=cc;if(cc>mx)mx=cc;} if(p[2]<zn)zn=p[2];if(p[2]>zx)zx=p[2];}
    sc=S*0.8/((mx-mn)||1);o=S/2;zmn=zn;zmx=zx;
    _insCache={sig:insSig,P,o,sc,zmn,zmx};
  }
  const ox=insView.x+insView.k*o, oy=insView.y+insView.k*o; sc*=insView.k;
  const pr=(x,y,z)=>{const p=cam.project(x,y,z);return [ox+sc*p[0],oy-sc*p[1]];};

  // UV checker: cells-per-UV-unit chosen so ~26 cells span the chart's UV bbox (visible, not aliased)
  let checkerN=0;
  if(d.colorBy==="uvcheck"&&uv){let umn=1e30,umx=-1e30,vmn=1e30,vmx=-1e30;
    for(let i=0;i<uv.length;i+=2){const U=uv[i],V=uv[i+1];if(U<umn)umn=U;if(U>umx)umx=U;if(V<vmn)vmn=V;if(V>vmx)vmx=V;}
    const diag=Math.hypot(umx-umn,vmx-vmn)||1;checkerN=26/diag;}

  if(gl){
    const L=ctx.loc3, nT=F.length/3;
    const k={tid,uv,vpe,sdpe:src.sdpe,comb:src.comb,Kb:fr.Kb,colorBy:d.colorBy,voxel:d.voxel,field:d.field,
             rs:resid?resid.scale:0,bs:blendF?blendF.scale:0,rk:resid?resid.kind:null,
             as:settings.autoScale,et:settings.errThresh};
    const changed=!iKey||iKey.tid!==k.tid||iKey.uv!==k.uv||iKey.vpe!==k.vpe||iKey.sdpe!==k.sdpe||
      iKey.comb!==k.comb||iKey.Kb!==k.Kb||iKey.colorBy!==k.colorBy||iKey.voxel!==k.voxel||
      iKey.field!==k.field||iKey.rs!==k.rs||iKey.bs!==k.bs||iKey.rk!==k.rk||
      iKey.as!==k.as||iKey.et!==k.et;
    if(changed){
      _iPos=_grow(_iPos,nT*9);_iCol=_grow(_iCol,nT*9);_iUV=_grow(_iUV,nT*6);
      const pos=_iPos,col=_iCol,uvb=_iUV,rgb=[0,0,0];
      for(let i=0;i<nT;i++){const t=3*i,a=F[t],b=F[t+1],c=F[t+2];
        if(fvox)voxColorRGB(fvox[i],rgb,0);
        else if(resid)residRGB(resid,i,rgb,0);
        else if(blendF)errColorRGB(blendF.val[i],blendF.scale,rgb,0);
        else{const sd=uv?sdTri([rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],
            [rest[3*c],rest[3*c+1],rest[3*c+2]],[uv[2*a],uv[2*a+1]],[uv[2*b],uv[2*b+1]],[uv[2*c],uv[2*c+1]]):4;
          triColorRGB(sd,d.colorBy==="sd"?null:(vpe?vpe[i]:null),fr.Kb,rgb,0);}
        const idx=[a,b,c];
        for(let m=0;m<3;m++){const vi=idx[m],po=9*i+3*m,uo=6*i+2*m;
          pos[po]=rest[3*vi];pos[po+1]=rest[3*vi+1];pos[po+2]=rest[3*vi+2];
          col[po]=rgb[0];col[po+1]=rgb[1];col[po+2]=rgb[2];
          uvb[uo]=uv?uv[2*vi]:0;uvb[uo+1]=uv?uv[2*vi+1]:0;}}
      gl.bindBuffer(gl.ARRAY_BUFFER,ctx.posBuf);gl.bufferData(gl.ARRAY_BUFFER,pos.subarray(0,nT*9),gl.DYNAMIC_DRAW);
      gl.bindBuffer(gl.ARRAY_BUFFER,ctx.colBuf);gl.bufferData(gl.ARRAY_BUFFER,col.subarray(0,nT*9),gl.DYNAMIC_DRAW);
      gl.bindBuffer(gl.ARRAY_BUFFER,iUVBuf);gl.bufferData(gl.ARRAY_BUFFER,uvb.subarray(0,nT*6),gl.DYNAMIC_DRAW);
      ctx.verts=nT*3;iKey=k;
    }
    gl.useProgram(ctx.prog3);
    gl.bindBuffer(gl.ARRAY_BUFFER,ctx.posBuf);gl.enableVertexAttribArray(L.p);gl.vertexAttribPointer(L.p,3,gl.FLOAT,false,0,0);
    gl.bindBuffer(gl.ARRAY_BUFFER,ctx.colBuf);gl.enableVertexAttribArray(L.c);gl.vertexAttribPointer(L.c,3,gl.FLOAT,false,0,0);
    gl.bindBuffer(gl.ARRAY_BUFFER,iUVBuf);gl.enableVertexAttribArray(L.uv);gl.vertexAttribPointer(L.uv,2,gl.FLOAT,false,0,0);
    gl.disableVertexAttribArray(L.sh);gl.vertexAttrib1f(L.sh,1.0);
    // pane-local CSS px: sx = zk*(fit.y + fit.x*qx) + vp.x, matching the 2d overlays' ox + sc*P.
    const zr=Math.max(Math.abs(zmn),Math.abs(zmx),1e-9);
    gl.uniform3f(L.piv,cam.pivot[0],cam.pivot[1],cam.pivot[2]);
    gl.uniformMatrix3fv(L.rot,false,cam.matrix());
    gl.uniform4f(L.fit,_insCache.sc,o,o,0.99/zr);    // (scale, ox, oy, depth normalization)
    gl.uniform2f(L.vp,insView.x,insView.y);
    gl.uniform1f(L.zk,insView.k);
    gl.uniform2f(L.res,S,S);                          // positions are CSS px; the viewport covers S*dpr
    gl.uniform1f(L.alpha,1.0);
    gl.uniform1f(L.chk,checkerN);
    gl.uniform1f(L.chkTint,0.14);
    gl.drawArrays(gl.TRIANGLES,0,ctx.verts);
  }

  if(candMode){const st=M.steps[M.inspect.step],cc=st&&st.cands[M.inspect.cand];
    if(cc&&cc.cutpath){const cp=cc.cutpath;
      ictx.lineJoin="round";
      const quads=(arr,fill,stroke,lw)=>{for(const q of (arr||[])){
        const a=pr(q[0],q[1],q[2]),b=pr(q[3],q[4],q[5]),c2=pr(q[6],q[7],q[8]),e2=pr(q[9],q[10],q[11]);
        ictx.fillStyle=fill;ictx.strokeStyle=stroke;ictx.lineWidth=lw;
        ictx.beginPath();ictx.moveTo(a[0],a[1]);ictx.lineTo(b[0],b[1]);ictx.lineTo(c2[0],c2[1]);ictx.lineTo(e2[0],e2[1]);
        ictx.closePath();ictx.fill();ictx.stroke();}};
      quads(cp.faces,"rgba(95,205,255,.11)","rgba(95,205,255,.38)",.6);
      quads(cp.membrane,"rgba(255,170,40,.15)","rgba(255,170,40,.62)",.9);
      const drawSegs=(segs,style,w)=>{if(!segs)return;ictx.strokeStyle=style;ictx.lineWidth=w;ictx.beginPath();
        for(const s of segs){const a=pr(s[0],s[1],s[2]),b=pr(s[3],s[4],s[5]);ictx.moveTo(a[0],a[1]);ictx.lineTo(b[0],b[1]);}
        ictx.stroke();};
      drawSegs(cp.connector,"rgba(0,0,0,.5)",3.4); drawSegs(cp.connector,"rgba(73,255,138,.97)",2.0);   // boundary connection
      drawSegs(cp.growth,"rgba(0,0,0,.5)",3.8);    drawSegs(cp.growth,"rgba(255,64,205,.98)",2.4);      // growth arc/ridge
    }}

  if(d.colorBy==="uvcheck"){const be=boundaryEdges(F);
    ictx.lineJoin="round";
    const path=()=>{ictx.beginPath();
      for(let i=0;i<be.length;i+=2){const p0=P[be[i]],p1=P[be[i+1]];
        ictx.moveTo(ox+sc*p0[0],oy-sc*p0[1]);ictx.lineTo(ox+sc*p1[0],oy-sc*p1[1]);}};
    ictx.strokeStyle="rgba(0,0,0,.55)";ictx.lineWidth=3.2;path();ictx.stroke();
    ictx.strokeStyle="rgba(255,170,30,.98)";ictx.lineWidth=1.7;path();ictx.stroke();}

  // lattice + cut planes come from the field snapshot in force at the playhead, so scrubbing across a refine
  // shows the grid that iteration was actually solved on
  const fldAt=curField(tid);
  if(d.voxgrid){const segs=voxGridSegs(fldAt, topo, M.meta?M.meta.res:null);
    if(segs){ictx.strokeStyle="rgba(90,170,225,.28)";ictx.lineWidth=.5;ictx.beginPath();
      for(let i=0;i<segs.length;i+=6){const p0=pr(segs[i],segs[i+1],segs[i+2]),p1=pr(segs[i+3],segs[i+4],segs[i+5]);
        ictx.moveTo(p0[0],p0[1]);ictx.lineTo(p1[0],p1[1]);}ictx.stroke();}}

  if(d.cutplanes){const fldc=fldAt;
    if(fldc&&fldc.cuts&&fldc.cuts.length){const cu=fldc.cuts,cg=fldc.cutg||null;
      ictx.lineWidth=1;
      let ng=0,ni=0;
      for(let i=0,q=0;i+11<cu.length;i+=12,q++){
        const flag=cg?cg[q]:0; if(flag===2)ni++;else if(flag)ng++;
        ictx.fillStyle=flag===2?"rgba(150,150,150,.22)":(flag?"rgba(39,200,216,.20)":"rgba(255,145,36,.20)");
        ictx.strokeStyle=flag===2?"rgba(160,168,176,.85)":(flag?"rgba(39,200,216,.92)":"rgba(255,145,36,.90)");
        const q0=pr(cu[i],cu[i+1],cu[i+2]),q1=pr(cu[i+3],cu[i+4],cu[i+5]),
              q2=pr(cu[i+6],cu[i+7],cu[i+8]),q3=pr(cu[i+9],cu[i+10],cu[i+11]);
        ictx.beginPath();ictx.moveTo(q0[0],q0[1]);ictx.lineTo(q1[0],q1[1]);
        ictx.lineTo(q2[0],q2[1]);ictx.lineTo(q3[0],q3[1]);ictx.closePath();ictx.fill();ictx.stroke();}
      ictx.fillStyle="rgba(255,145,36,.85)";ictx.font="9px ui-monospace,monospace";
      ictx.fillText(((cu.length/12|0)-ng-ni)+" cut faces"+(ng?" + "+ng+" collar":"")
        +(ni?" + "+ni+" insulated":""),6,24);}
    else{
      ictx.fillStyle="rgba(37,208,208,.55)";ictx.font="9px ui-monospace,monospace";
      ictx.fillText(fldc?"no cut faces recorded @ this chart":"no field snapshot @ this frame",6,24);}}

  if(d.samples){const sp=M.samples&&M.samples[tid];
    if(sp&&sp.pos){ictx.fillStyle="rgba(255,70,215,.9)";
      for(let i=0;i<sp.pos.length;i+=3){const p=pr(sp.pos[i],sp.pos[i+1],sp.pos[i+2]);
        ictx.fillRect(p[0]-.9,p[1]-.9,1.8,1.8);}
      ictx.fillStyle="rgba(255,70,215,.8)";ictx.font="9px ui-monospace,monospace";
      ictx.fillText((sp.pos.length/3)+" samples",6,12);}}
}
