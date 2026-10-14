"use strict";
import {fmtB} from "../core/format.js";
import {request as requestPayload, state as payloadState, error as payloadError, PAYLOAD} from "../stream/payload.js";
import {bbox2} from "../core/math.js";
import {voxColorRGB} from "../core/ramps.js";
import {sdTri, triColorRGB, densityField, residRGB, boundaryEdges, seamFaces} from "../core/metrics.js";
import {derive} from "../core/derived.js";
import {initGL3, resetProgramState2, resetProgramState3, resizeAndClear} from "../core/gl.js";
import {UI} from "../components/colorsrc.js";
import {createSplitPanes} from "../components/splitpane.js";

const $=s=>document.querySelector(s);   // the mode's own #finepanel controls only

// ---------- mode state ----------
let ctx=null, store=null, session=null;   // handed in at init
let fineLevel="fine";      // which half: coarse | fine | overlay (coarse wire over fine fill)
let fineColor="uvcheck";   // per-tri coloring: uvcheck | density | sd | chart | seam | flat
let fineDraw="both";       // both | fill | wire  (wire auto-suppressed above FINE_WIRE_CAP tris)
let fineIsland=-1;         // packed chart id to show on its own; -1 = all islands (the default, and the only option when there is one)
const split=createSplitPanes({pitch:.5,yaw:.6,paneLocal:true});   // 3D left / UV right; the UV pane's GL viewport starts at midX
const schedule=()=>ctx.shell.schedule();

const FINE_WIRE_CAP = 300000; // above this the wireframe is solid black noise -- drop it and say so
const FINE_TRI_CAP  = 4000000;// above this the expanded flat-shaded VBOs stop being a sane thing to build
const SEAM_DRAW_CAP = 200000; // seam edges drawn as one 2d path; past this say so instead of stalling the frame


// The half's geometry lands through the shared payload lifecycle; its topology registers once the arrays are in
function ensureXfer(part){
  const x=store.xfer&&store.xfer[part]; if(!x)return false;
  const ready=requestPayload(x,"mesh");
  if(ready&&x.F&&x.rest&&!store.topo[x.topo])store.topo[x.topo]={rest:x.rest,F:x.F};
  return ready;}

// ---------- island selection ----------
// The per-face chart id streamed with each half is the packed atlas cell: one final chart or one hoisted island.
// A half without the array (nchart == 1, or a capture that predates it on the coarse half) always shows whole.
function fineIslands(x){ return derive(x,"islands",[x.chart],()=>{
  const out=[];
  if(x.chart){const cnt=new Map();
    for(let t=0;t<x.chart.length;t++){const c=x.chart[t];cnt.set(c,(cnt.get(c)||0)+1);}
    for(const [id,nt] of cnt)out.push({id,nt});
    out.sort((a,b)=>a.id-b.id);}
  return out;});}
// the faces of x to draw: the whole half, or the selected island with a map back to the full-mesh tri index
function fineSel(x){
  if(fineIsland<0||!x.chart)return {F:x.F,tri:null,all:true,n:x.F.length/3};
  return derive(x,"sel",[x.chart,fineIsland],()=>{
  const ch=x.chart,nT=ch.length;let n=0;
  for(let t=0;t<nT;t++)if(ch[t]===fineIsland)n++;
  const F=new Int32Array(3*n),tri=new Int32Array(n);let k=0;
  for(let t=0;t<nT;t++){if(ch[t]!==fineIsland)continue;
    tri[k]=t;F[3*k]=x.F[3*t];F[3*k+1]=x.F[3*t+1];F[3*k+2]=x.F[3*t+2];k++;}
  return {F,tri,all:false,island:fineIsland,n};});}
let _islSel=null;
function syncIslandSelect(x){
  const el=$("#fineisland"); if(!el)return;
  const isl=fineIslands(x);
  if(_islSel&&_islSel.x===x&&_islSel.n===isl.length)return;   // rebuilt only when the half or its chart list changes
  _islSel={x,n:isl.length};
  const multi=isl.length>1;
  let html=`<option value="-1">${multi?`all · ${isl.length} islands`:"all"}</option>`;
  if(multi)for(const s of isl)html+=`<option value="${s.id}">island ${s.id} · ${s.nt.toLocaleString()} tris</option>`;
  el.innerHTML=html;el.disabled=!multi;
  if(fineIsland>=0&&!isl.some(s=>s.id===fineIsland))fineIsland=-1;
  el.value=String(fineIsland);}

const UV_FIT_LO=-0.5, UV_FIT_HI=1.5;
function fineUVFit(x){ return derive(x,"fit",[x.uv],()=>{
  const uv=x.uv,n=uv.length/2,raw=bbox2(uv);
  let mnx=1e30,mny=1e30,mxx=-1e30,mxy=-1e30,clipped=0;
  for(let i=0;i<n;i++){const u=uv[2*i],v=uv[2*i+1];
    if(u<UV_FIT_LO||u>UV_FIT_HI||v<UV_FIT_LO||v>UV_FIT_HI){clipped++;continue;}
    if(u<mnx)mnx=u; if(u>mxx)mxx=u; if(v<mny)mny=v; if(v>mxy)mxy=v;}
  const bogus=clipped>0.02*n;                       // not a few strays -> the map isn't in the expected space
  if(bogus||clipped===n){mnx=raw[0];mny=raw[1];mxx=raw[2];mxy=raw[3];}
  return {mnx,mny,mxx,mxy,clipped,raw,bogus};});}
// halves that take part in a frame: all loaded ones, or -- with an island picked -- only those that carry chart ids
function frameHalves(field,isl){
  const halves=["coarse","fine"].map(p=>store.xfer[p]).filter(x=>x&&payloadState(x)===PAYLOAD.READY&&x[field]);
  const tagged=isl<0?halves:halves.filter(x=>x.chart);
  return tagged.length?tagged:halves;}
const _fuvCache={};                     // one slot per island id: the checker (whole atlas) and the pane (selection) alternate
function fineFrameUV(bAll){
  const isl=bAll?-1:fineIsland;
  const halves=frameHalves("uv",isl),c=_fuvCache[isl];
  if(c&&c.key===halves.length&&c.a===halves[0]&&c.b===halves[1])return c;
  let mnx=1e30,mny=1e30,mxx=-1e30,mxy=-1e30;
  for(const x of halves){
    if(isl<0||!x.chart){const f=fineUVFit(x);
      if(f.mnx<mnx)mnx=f.mnx; if(f.mny<mny)mny=f.mny; if(f.mxx>mxx)mxx=f.mxx; if(f.mxy>mxy)mxy=f.mxy;continue;}
    const F=fineSel(x).F,uv=x.uv;
    for(let i=0;i<F.length;i++){const u=uv[2*F[i]],v=uv[2*F[i]+1];
      if(u<mnx)mnx=u; if(u>mxx)mxx=u; if(v<mny)mny=v; if(v>mxy)mxy=v;}}
  if(mnx>mxx){mnx=0;mny=0;mxx=1;mxy=1;}           // nothing to frame (empty selection)
  _fuvCache[isl]={key:halves.length,a:halves[0],b:halves[1],mnx,mny,mxx,mxy};
  return _fuvCache[isl];}
function fineCheckerN(x){
  const f=fineFrameUV(true);                     // texel density is a property of the whole atlas, not the pick
  return 26/(Math.hypot(f.mxx-f.mnx,f.mxy-f.mny)||1);}
let _f3Cache=null;
function fineFrame3(){
  const halves=frameHalves("rest",fineIsland),c=_f3Cache;
  if(c&&c.island===fineIsland&&c.key===halves.length&&c.a===halves[0]&&c.b===halves[1])return c;
  const mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  const each=(x,fn)=>{const r=x.rest;
    if(fineIsland<0||!x.chart){for(let i=0;i<r.length;i+=3)fn(r,i);return;}
    const F=fineSel(x).F;for(let i=0;i<F.length;i++)fn(r,3*F[i]);};
  for(const x of halves)each(x,(r,i)=>{for(let k=0;k<3;k++){const v=r[i+k];if(v<mn[k])mn[k]=v;if(v>mx[k])mx[k]=v;}});
  if(mn[0]>mx[0]){mn[0]=mn[1]=mn[2]=0;mx[0]=mx[1]=mx[2]=0;}
  const piv=[(mn[0]+mx[0])/2,(mn[1]+mx[1])/2,(mn[2]+mx[2])/2];
  let rad=0;
  for(const x of halves)each(x,(r,i)=>{const d=Math.hypot(r[i]-piv[0],r[i+1]-piv[1],r[i+2]-piv[2]);if(d>rad)rad=d;});
  _f3Cache={key:halves.length,a:halves[0],b:halves[1],island:fineIsland,piv,rad:Math.max(rad,1e-9)};
  return _f3Cache;}

function fineNormals(x){ return derive(x,"normals",[x.F,x.rest],()=>{
  const F=x.F,P=x.rest,nV=P.length/3,nT=F.length/3;
  const canon=new Int32Array(nV),seen=new Map();
  for(let v=0;v<nV;v++){const k=P[3*v]+","+P[3*v+1]+","+P[3*v+2];
    const hit=seen.get(k); if(hit===undefined){seen.set(k,v);canon[v]=v;} else canon[v]=hit;}
  const acc=new Float64Array(3*nV);
  for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
    const e1x=P[3*b]-P[3*a],e1y=P[3*b+1]-P[3*a+1],e1z=P[3*b+2]-P[3*a+2];
    const e2x=P[3*c]-P[3*a],e2y=P[3*c+1]-P[3*a+1],e2z=P[3*c+2]-P[3*a+2];
    const nx=e1y*e2z-e1z*e2y,ny=e1z*e2x-e1x*e2z,nz=e1x*e2y-e1y*e2x;   // length = 2·area -> area weighting
    for(let k=0;k<3;k++){const o=3*canon[F[3*t+k]];acc[o]+=nx;acc[o+1]+=ny;acc[o+2]+=nz;}}
  const N=new Float32Array(3*nV);
  for(let v=0;v<nV;v++){const o=3*canon[v];
    const l=Math.hypot(acc[o],acc[o+1],acc[o+2])||1;
    N[3*v]=acc[o]/l;N[3*v+1]=acc[o+1]/l;N[3*v+2]=acc[o+2]/l;}
  return N;});}
function fineDiag(x){ return derive(x,"diag",[x.F,x.uv,x.rest],()=>{
  const F=x.F,uv=x.uv,rest=x.rest,nT=F.length/3;
  let inv=0,degen=0;
  for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
    const ar=(uv[2*b]-uv[2*a])*(uv[2*c+1]-uv[2*a+1])-(uv[2*b+1]-uv[2*a+1])*(uv[2*c]-uv[2*a]);
    if(ar<0)inv++;
    else if(!(Math.abs(ar)>1e-20)){                        // zero UV area: only a defect if it has 3D area
      const e1x=rest[3*b]-rest[3*a],e1y=rest[3*b+1]-rest[3*a+1],e1z=rest[3*b+2]-rest[3*a+2];
      const e2x=rest[3*c]-rest[3*a],e2y=rest[3*c+1]-rest[3*a+1],e2z=rest[3*c+2]-rest[3*a+2];
      const nx=e1y*e2z-e1z*e2y,ny=e1z*e2x-e1x*e2z,nz=e1x*e2y-e1y*e2x;
      if(Math.hypot(nx,ny,nz)>1e-20)degen++;}}
  return {inv,degen,offAtlas:fineUVFit(x).clipped,nT};});}

function fineTriColors(x){
  const F=x.F,nT=F.length/3,col=new Uint8Array(3*nT),rgb=[0,0,0];
  const put=t=>{col[3*t]=255*rgb[0];col[3*t+1]=255*rgb[1];col[3*t+2]=255*rgb[2];};
  let legend="";
  if(fineColor==="chart"){
    const ch=x.chart;
    for(let t=0;t<nT;t++){voxColorRGB(ch?ch[t]:0,rgb,0);put(t);}
    legend=`chart id · ${x.nchart} chart${x.nchart===1?"":"s"}`+(ch?"":" (one chart — no per-face id streamed)");
  }else if(fineColor==="seam"){
    const sf=seamFaces(F);let n=0;
    for(let t=0;t<nT;t++){if(sf[t]){rgb[0]=1;rgb[1]=.62;rgb[2]=.18;++n;}else{rgb[0]=.17;rgb[1]=.19;rgb[2]=.22;}put(t);}
    legend=`orange = touches a UV boundary (seam or open edge) · ${n} of ${nT} faces`;
  }else if(fineColor==="density"){
    const d=densityField(store.topo[x.topo],x.uv);
    if(!d){for(let t=0;t<nT;t++){rgb[0]=rgb[1]=rgb[2]=.35;put(t);}legend="density unavailable";}
    else{for(let t=0;t<nT;t++){residRGB(d,t,rgb,0);put(t);}
      legend=`UV density (area ratio ÷ chart mean) · white 1:1, blue compressed, red stretched (±${Math.pow(2,d.scale).toFixed(1)}×)`;}
  }else if(fineColor==="uvcheck"){
    col.fill(128);
    legend="UV checker · cell size on the 3D surface = texel density · cyan = UV grid lines · orange = seams / open edges";
  }else if(fineColor==="sd"){
    const rest=x.rest,uv=x.uv;
    for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
      const sd=sdTri([rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],
                     [rest[3*c],rest[3*c+1],rest[3*c+2]],[uv[2*a],uv[2*a+1]],[uv[2*b],uv[2*b+1]],[uv[2*c],uv[2*c+1]]);
      triColorRGB(sd,null,null,rgb,0);put(t);}
    legend="SD distortion · 4 = isometric, black = flipped/degenerate";
  }else{
    for(let t=0;t<nT;t++){rgb[0]=.42;rgb[1]=.50;rgb[2]=.60;put(t);}
    legend="flat";
  }
  return {col,legend};}

const _fineGL={};
function fineGL(gl,x,part){
  const key=part+"|"+fineColor+"|"+fineIsland;
  let g=_fineGL[part];
  if(g&&g.key===key&&g.x===x)return g;              // x identity too: a re-captured half must not serve stale VBOs
  const sel=fineSel(x),F=sel.F,rest=x.rest,uv=x.uv,nT=F.length/3;
  if(nT>FINE_TRI_CAP){console.warn("fine: "+nT+" tris exceeds FINE_TRI_CAP");return null;}
  const tc=fineTriColors(x);                        // per full-mesh tri; sel.tri maps a drawn tri back to it
  const p3=new Float32Array(9*nT),puv=new Float32Array(6*nT),cv=new Uint8Array(9*nT),sh=new Uint8Array(3*nT);
  const N=fineNormals(x);
  const ll=Math.hypot(.38,.55,.74),L=[.38/ll,.55/ll,.74/ll];   // fixed world light direction (unit)
  for(let t=0;t<nT;t++){const ot=sel.tri?sel.tri[t]:t;
    for(let k=0;k<3;k++){const v=F[3*t+k],o=9*t+3*k;
      p3[o]=rest[3*v];p3[o+1]=rest[3*v+1];p3[o+2]=rest[3*v+2];
      cv[o]=tc.col[3*ot];cv[o+1]=tc.col[3*ot+1];cv[o+2]=tc.col[3*ot+2];
      // two-sided, so a back-facing patch reads instead of going black
      sh[3*t+k]=Math.abs(N[3*v]*L[0]+N[3*v+1]*L[1]+N[3*v+2]*L[2])*255;
      puv[6*t+2*k]=uv[2*v];puv[6*t+2*k+1]=uv[2*v+1];}}
  const bWire=nT<=FINE_WIRE_CAP;
  let w3=null,wuv=null;
  if(bWire){w3=new Float32Array(18*nT);wuv=new Float32Array(12*nT);
    for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2],e=[a,b,b,c,c,a];
      for(let k=0;k<6;k++){const v=e[k];
        w3[18*t+3*k]=rest[3*v];w3[18*t+3*k+1]=rest[3*v+1];w3[18*t+3*k+2]=rest[3*v+2];
        wuv[12*t+2*k]=uv[2*v];wuv[12*t+2*k+1]=uv[2*v+1];}}}
  if(!g){g={b:{p3:gl.createBuffer(),puv:gl.createBuffer(),col:gl.createBuffer(),sh:gl.createBuffer(),
              w3:gl.createBuffer(),wuv:gl.createBuffer()}};_fineGL[part]=g;}
  const up=(buf,data)=>{gl.bindBuffer(gl.ARRAY_BUFFER,buf);gl.bufferData(gl.ARRAY_BUFFER,data,gl.STATIC_DRAW);};
  up(g.b.p3,p3);up(g.b.puv,puv);up(g.b.col,cv);up(g.b.sh,sh);
  if(bWire){up(g.b.w3,w3);up(g.b.wuv,wuv);}
  g.key=key;g.x=x;g.n=3*nT;g.nw=bWire?6*nT:0;
  g.legend=tc.legend+(sel.all?"":` · island ${fineIsland} · ${nT.toLocaleString()} of ${(x.F.length/3).toLocaleString()} tris`);
  return g;}

function fineDrawPane(ctx,g,x,pane,rect,dpr,wireOnly,wireRGB){
  const gl=ctx.gl,pw=rect.w,ph=rect.h,v=split.views[pane];
  gl.viewport(Math.round(rect.x*dpr),0,Math.round(pw*dpr),Math.round(ph*dpr));   // viewport is integral
  const bFill=!wireOnly&&fineDraw!=="wire", bWire=g.nw>0&&(wireOnly||fineDraw!=="fill");
  const chk=(fineColor==="uvcheck")?fineCheckerN(x):0;
  if(pane===0){
    if(!initGL3(ctx))return null;
    const L3=ctx.loc3,fr=fineFrame3();
    const S3=Math.min(pw,ph)*0.42/fr.rad, ox3=pw/2, oy3=ph/2;
    split.cam.setPivot(fr.piv);
    const R=split.cam.matrix();
    gl.useProgram(ctx.prog3);
    if(wireOnly){gl.disable(gl.DEPTH_TEST);}else{gl.enable(gl.DEPTH_TEST);gl.depthFunc(gl.LEQUAL);}
    gl.uniform3f(L3.piv,fr.piv[0],fr.piv[1],fr.piv[2]);
    gl.uniformMatrix3fv(L3.rot,false,R);
    gl.uniform4f(L3.fit,S3*dpr,ox3*dpr,oy3*dpr,0.9/fr.rad);
    gl.uniform2f(L3.res,pw*dpr,ph*dpr);
    gl.uniform2f(L3.vp,v.x*dpr,v.y*dpr);
    gl.uniform1f(L3.zk,v.k);
    if(bFill){
      gl.uniform1f(L3.alpha,1.0);gl.uniform1f(L3.chk,chk);
      gl.bindBuffer(gl.ARRAY_BUFFER,g.b.p3);gl.enableVertexAttribArray(L3.p);gl.vertexAttribPointer(L3.p,3,gl.FLOAT,false,0,0);
      gl.bindBuffer(gl.ARRAY_BUFFER,g.b.col);gl.enableVertexAttribArray(L3.c);gl.vertexAttribPointer(L3.c,3,gl.UNSIGNED_BYTE,true,0,0);
      gl.bindBuffer(gl.ARRAY_BUFFER,g.b.sh);gl.enableVertexAttribArray(L3.sh);gl.vertexAttribPointer(L3.sh,1,gl.UNSIGNED_BYTE,true,0,0);
      gl.bindBuffer(gl.ARRAY_BUFFER,g.b.puv);gl.enableVertexAttribArray(L3.uv);gl.vertexAttribPointer(L3.uv,2,gl.FLOAT,false,0,0);
      gl.drawArrays(gl.TRIANGLES,0,g.n);}
    if(bWire){
      gl.disableVertexAttribArray(L3.c);gl.disableVertexAttribArray(L3.sh);gl.disableVertexAttribArray(L3.uv);
      gl.vertexAttrib3f(L3.c,wireRGB[0],wireRGB[1],wireRGB[2]);gl.vertexAttrib1f(L3.sh,1.0);
      gl.uniform1f(L3.alpha,wireOnly?0.85:0.10);gl.uniform1f(L3.chk,0);   // a checkered wire is noise
      gl.bindBuffer(gl.ARRAY_BUFFER,g.b.w3);gl.enableVertexAttribArray(L3.p);gl.vertexAttribPointer(L3.p,3,gl.FLOAT,false,0,0);
      gl.drawArrays(gl.LINES,0,g.nw);}
    resetProgramState3(ctx);
    // Same transform the vertex shader just applied, in canvas CSS px (device px / dpr, plus the pane origin).
    return vi=>{
      const px=x.rest[3*vi]-fr.piv[0], py=x.rest[3*vi+1]-fr.piv[1], pz=x.rest[3*vi+2]-fr.piv[2];
      const qx=R[0]*px+R[3]*py+R[6]*pz, qy=R[1]*px+R[4]*py+R[7]*pz;
      return [rect.x+v.k*(ox3+S3*qx)+v.x, v.k*(oy3-S3*qy)+v.y];};
  }
  const ft=fineFrameUV(),mnx=ft.mnx,mny=ft.mny,mxx=ft.mxx,mxy=ft.mxy;
  const pad=24,sw=mxx-mnx||1,sh2=mxy-mny||1;
  const s=Math.min((pw-2*pad)/sw,(ph-2*pad)/sh2);
  const ox=(pw-s*sw)/2-s*mnx, oy=(ph-s*sh2)/2+s*mxy;
  const L2=ctx.loc2;
  resetProgramState2(ctx);                       // useProgram(prog2) + the chk/alpha the solve view expects
  gl.uniform4f(L2.fit,ox*dpr,oy*dpr,s*dpr,0);
  gl.uniform3f(L2.vw,v.k,0,0);
  gl.uniform2f(L2.vp,v.x*dpr,v.y*dpr);
  gl.uniform2f(L2.res,pw*dpr,ph*dpr);
  if(bFill){
    gl.uniform1f(L2.alpha,1.0);gl.uniform1f(L2.chk,chk);   // p IS the uv here, so the checker is free
    gl.bindBuffer(gl.ARRAY_BUFFER,g.b.puv);gl.enableVertexAttribArray(L2.p);gl.vertexAttribPointer(L2.p,2,gl.FLOAT,false,0,0);
    gl.bindBuffer(gl.ARRAY_BUFFER,g.b.col);gl.enableVertexAttribArray(L2.c);gl.vertexAttribPointer(L2.c,3,gl.UNSIGNED_BYTE,true,0,0);
    gl.drawArrays(gl.TRIANGLES,0,g.n);}
  if(bWire){
    gl.disableVertexAttribArray(L2.c);gl.vertexAttrib3f(L2.c,wireRGB[0],wireRGB[1],wireRGB[2]);
    gl.uniform1f(L2.alpha,wireOnly?0.85:0.10);gl.uniform1f(L2.chk,0);
    gl.bindBuffer(gl.ARRAY_BUFFER,g.b.wuv);gl.enableVertexAttribArray(L2.p);gl.vertexAttribPointer(L2.p,2,gl.FLOAT,false,0,0);
    gl.drawArrays(gl.LINES,0,g.nw);}
  return vi=>[rect.x+v.k*(ox+s*x.uv[2*vi])+v.x, v.k*(oy-s*x.uv[2*vi+1])+v.y];}

// ---------- the floating panel's stat block ----------
function fineStatLine(part){
  const h=store.xfer[part];
  const lbl=`<span style="color:#7d8794">${part}</span>`;
  if(!h)return `<div style="display:flex;justify-content:space-between;gap:10px">${lbl}<span>—</span></div>`;
  const inj=h.inj<0?"injectivity not checked":(h.inj?"injective":"HAS INVERTED TRIS");
  const extra=(part==="fine"&&h.split>0)?` · +${h.split} seam dups`:"";
  const ps=payloadState(h),err=payloadError(h);
  const state=ps===PAYLOAD.UNAVAILABLE?` · <span style="color:#ff8b6b">unavailable${err?" ("+err+")":""}</span>`
    :ps===PAYLOAD.LOADING?" \u00b7 loading\u2026":"";
  let defects="";
  if(ps===PAYLOAD.READY){                          // measured here, not taken on trust from the inj flag
    const d=fineDiag(h),f=fineUVFit(h),bad=[];
    if(d.inv)bad.push(`${d.inv} inverted`);
    if(d.degen)bad.push(`${d.degen} collapsed`);
    if(d.offAtlas)bad.push(`${d.offAtlas} vert${d.offAtlas===1?"":"s"} off-atlas`);
    defects=bad.length
      ? `<div style="color:#ff8b6b">⚠ ${bad.join(" · ")}</div>`
        +(d.offAtlas?`<div style="color:#7d8794">raw uv u[${f.raw[0].toFixed(2)},${f.raw[2].toFixed(2)}] `
          +`v[${f.raw[1].toFixed(2)},${f.raw[3].toFixed(2)}] — `
          +(f.bogus?"too many strays to reject; fitting the raw box":"fitted to the robust box")+`</div>`:"")
      : `<div style="color:#7fd08f">map clean: no inverted, collapsed or off-atlas</div>`;}
  return `<div style="display:flex;justify-content:space-between;gap:10px">${lbl}`
    +`<span>${h.nv.toLocaleString()} v · ${h.nt.toLocaleString()} t · ${fmtB(h.bytes)}</span></div>`
    +`<div style="color:#7d8794">${inj}${extra}${state}</div>`+defects;}
function renderFineStats(nt){
  const el=$("#finestats");if(!el)return;
  const cap=(nt!=null&&nt>FINE_WIRE_CAP&&fineDraw!=="fill")
    ? `<div style="color:${UI.warn}">wire suppressed above ${(FINE_WIRE_CAP/1000)|0}k tris</div>` : "";
  el.innerHTML=fineStatLine("coarse")+fineStatLine("fine")+cap;}

// ---------- the stage ----------
function drawFine(v){
  const W=v.w,H=v.h,midX=W/2,dpr=v.dpr,mctx=v.mctx;
  v.clear();                                            // full-redraw mode: always draws something
  const msg=t=>{mctx.fillStyle=UI.muted;mctx.font="13px monospace";mctx.fillText(t,20,30);};
  const ctx=v.glctx;
  if(ctx)resizeAndClear(ctx,v.mesh.width,v.mesh.height);
  const prim=fineLevel==="coarse"?"coarse":"fine";
  const ovl=fineLevel==="overlay"?"coarse":null;
  const px=store.xfer[prim];
  renderFineStats(px?px.nt:null);
  const leg=$("#finelegend");
  if(!px){msg("no back-transfer streamed — this capture predates the xfer events, or both halves were skipped");
    if(leg)leg.innerHTML="";return;}
  const bReady=ensureXfer(prim);                       // FIRST ENTRY is what kicks the /bin fetch
  const ovReady=ovl?ensureXfer(ovl):false;
  if(!bReady){
    msg(payloadState(px)===PAYLOAD.UNAVAILABLE ? `${prim} half unavailable — ${payloadError(px)||"skipped by VizTransferMaxMB"}`
                   : `loading ${prim} mesh… ${fmtB(px.bytes)}`);
    if(leg)leg.innerHTML="";return;}
  if(!ctx){msg("WebGL unavailable — fine mode needs it (the meshes are far too heavy for canvas2d)");return;}
  syncIslandSelect(px);                                 // the list follows the half on screen; a stale pick resets to all
  const sel=fineSel(px);
  if(!sel.all)renderFineStats(sel.n);                   // wire cap applies to what is drawn, not the whole half
  if(sel.n===0){msg(`island ${fineIsland} has no faces on the ${prim} half`);if(leg)leg.innerHTML="";return;}
  const g=fineGL(ctx.gl,px,prim);
  if(!g){msg(`${sel.n.toLocaleString()} triangles exceeds the viewer's cap`);return;}
  const gOv=(ovl&&ovReady)?fineGL(ctx.gl,store.xfer[ovl],ovl):null;
  const tag=sel.all?"":`  · island ${fineIsland}`;
  const panes=[{x:0,w:midX,h:H},{x:midX,w:W-midX,h:H}],scr=[];
  for(let p=0;p<2;p++){
    scr[p]=fineDrawPane(ctx,g,px,p,panes[p],dpr,false,[0.71,0.78,0.86]);
    if(gOv)fineDrawPane(ctx,gOv,store.xfer[ovl],p,panes[p],dpr,true,[0.29,1.0,0.54]);}
  ctx.gl.viewport(0,0,ctx.canvas.width,ctx.canvas.height);
  if(fineColor==="uvcheck"){
    const be=boundaryEdges(sel.F);
    if(be.length/2>SEAM_DRAW_CAP){mctx.fillStyle=UI.warn;mctx.font="12px monospace";
      mctx.fillText(`${be.length/2} seam edges — too many to overlay`,12,38);}
    else for(let p=0;p<2;p++){const sc=scr[p]; if(!sc)continue;
      mctx.save();mctx.beginPath();mctx.rect(panes[p].x,0,panes[p].w,H);mctx.clip();mctx.lineJoin="round";
      const path=()=>{mctx.beginPath();
        for(let i=0;i<be.length;i+=2){const a=sc(be[i]),b=sc(be[i+1]);mctx.moveTo(a[0],a[1]);mctx.lineTo(b[0],b[1]);}};
      mctx.strokeStyle="rgba(0,0,0,.55)";mctx.lineWidth=3.2;path();mctx.stroke();
      mctx.strokeStyle="rgba(255,170,30,.98)";mctx.lineWidth=1.7;path();mctx.stroke();
      mctx.restore();}}
  // labels + divider on the 2d overlay
  mctx.strokeStyle="#232b35";mctx.lineWidth=1;mctx.beginPath();mctx.moveTo(midX,0);mctx.lineTo(midX,H);mctx.stroke();
  mctx.font="12px monospace";mctx.fillStyle="#8b97a5";
  mctx.fillText(`${prim} · rest surface${tag}${gOv?"  (+ coarse wire)":""}`,12,20);
  mctx.fillText(`${prim} · atlas UVs${tag}${gOv?"  (+ coarse wire)":""}`,midX+12,20);
  mctx.fillStyle=UI.muted;
  mctx.fillText("3D: drag rotate · shift-drag pan · scroll zoom  |  dbl-click reset",12,H-12);
  if(ovl&&!ovReady)mctx.fillText("coarse overlay unavailable",midX+12,H-12);
  if(leg)leg.innerHTML=g.legend||"";}

function wirePanel(){
  const sel=(id,fn)=>{const el=$(id);if(el)el.addEventListener("change",e=>{fn(e.target.value);schedule();});};
  sel("#finelevel",v=>{fineLevel=v;});
  sel("#finecolor",v=>{fineColor=v;});
  sel("#finedraw",v=>{fineDraw=v;});
  sel("#fineisland",v=>{const id=parseInt(v,10);fineIsland=id>=0?id:-1;
    split.resetViews();});                              // the frame moves to the pick; a stale pan/zoom would hide it
  split.wireZoomButtons(()=>ctx.shell.stageView().mesh,schedule);
}

export const mode={
  id:"xfer", label:"back transfer",
  icon:`<svg viewBox="0 0 24 24"><path d="M4 9h13M13.5 5.5 17 9l-3.5 3.5"/><path d="M20 15H7M10.5 11.5 7 15l3.5 3.5"/></svg>`,
  chrome:{ribbon:0,transport:0,right:1,inset:0,legend:0,zoom:1,panel:"#finepanel"},   // zoom pads shown
  avail:m=>m.done,
  init(c){ctx=c;store=c.store;session=c.session;wirePanel();},
  enter(){
    split.active=true;
    session.inspect=null; session.bigView=null;
    schedule();
  },
  exit(){split.active=false;},
  draw(v,structural){
    ctx.timeline.syncLog(structural);   // the right column keeps the decision timeline here
    drawFine(v);
  },
  // left pane = rotate (shift = pan), right pane = pan
  onPointer(type,e,v){if(split.onPointer(type,e,v))schedule();},
  onWheel(e,v){split.onWheel(e,v);schedule();},
  // no keys (1..5 pick a mode and belong to the dispatcher).
  onKey(){}
};
export default mode;
