"use strict";

import {turbo} from "../core/ramps.js";
import {CUBE_EDGES} from "../core/draw2d.js";
import {derive} from "../core/derived.js";

export function voxGridSegs(fld,topo,metaRes){
  if(!fld)return uniformSegs(null,topo,metaRes);
  return derive(fld,"voxsegs",[fld.leaves||null,topo?topo.rest:null,fld.res,metaRes],()=>voxSegsOf(fld,topo,metaRes));}   // constant per topology
function voxSegsOf(fld,topo,metaRes){
  // ADAPTIVE grid: draw the octree LEAF BOXES (mixed sizes) rather than a uniform res lattice.
  if(fld.leaves&&fld.leaves.length){
    const segs=[];
    const cor=(L,c)=>[ (c&4)?L[3]:L[0], (c&2)?L[4]:L[1], (c&1)?L[5]:L[2] ];   // corner bit = (x,y,z) hi/lo
    for(const L of fld.leaves)
      for(let c0=0;c0<8;c0++)for(let bit=1;bit<=4;bit<<=1){const c1=c0^bit; if(c1>c0){const p0=cor(L,c0),p1=cor(L,c1); segs.push(p0[0],p0[1],p0[2],p1[0],p1[1],p1[2]);}}
    return segs;
  }
  return uniformSegs(fld,topo,metaRes);}
// UNIFORM grid: (res+1)^2 lines per axis spanning the padded rest AABB, exactly joule.cpp's lattice placement
function uniformSegs(fld,topo,metaRes){
  const res=fld&&fld.res!=null?fld.res:(metaRes!=null?metaRes:null);
  if(!topo||!topo.rest||!res||res<1)return null;
  const rest=topo.rest;let pmin=[1e30,1e30,1e30],pmax=[-1e30,-1e30,-1e30];
  for(let i=0;i<rest.length;i+=3)for(let d=0;d<3;d++){const c=rest[i+d];if(c<pmin[d])pmin[d]=c;if(c>pmax[d])pmax[d]=c;}
  for(let d=0;d<3;d++){const pad=(pmax[d]-pmin[d])*1e-3+1e-9;pmin[d]-=pad;pmax[d]+=pad;}
  const ext=Math.max(pmax[0]-pmin[0],pmax[1]-pmin[1],pmax[2]-pmin[2]),s=res/(ext||1);
  const step=1/s;                                     // world spacing between lattice planes
  const segs=[];                                      // (res+1)^2 lines per axis, spanning the cube
  for(let ax=0;ax<3;ax++){const u=(ax+1)%3,v=(ax+2)%3;
    for(let iu=0;iu<=res;iu++)for(let iv=0;iv<=res;iv++){
      const p0=[0,0,0],p1=[0,0,0];
      p0[u]=p1[u]=pmin[u]+iu*step; p0[v]=p1[v]=pmin[v]+iv*step;
      p0[ax]=pmin[ax]; p1[ax]=pmin[ax]+res*step;      // spans lc=0..res along ax
      segs.push(p0[0],p0[1],p0[2],p1[0],p1[1],p1[2]);}}
  return segs;}

export function voxGridParams(fld,topo,metaRes){
  const res=fld&&fld.res!=null?fld.res:(metaRes!=null?metaRes:null);
  if(!topo||!topo.rest||!res||res<1)return null;
  const rest=topo.rest;let pmin=[1e30,1e30,1e30],pmax=[-1e30,-1e30,-1e30];
  for(let i=0;i<rest.length;i+=3)for(let d=0;d<3;d++){const c=rest[i+d];if(c<pmin[d])pmin[d]=c;if(c>pmax[d])pmax[d]=c;}
  for(let d=0;d<3;d++){const pad=(pmax[d]-pmin[d])*1e-3+1e-9;pmin[d]-=pad;pmax[d]+=pad;}
  const s=res/(Math.max(pmax[0]-pmin[0],pmax[1]-pmin[1],pmax[2]-pmin[2])||1);
  return {pmin,s,res};}

function depthPalette(n){
  const N=Math.max(1,n|0),out=new Array(N);
  for(let i=0;i<N;i++)out[i]=turbo(N===1?0.5:i/(N-1));
  return out;}
// Per-leaf histogram of leafdepth[], cached on the field (re-derived when the leaf array changes).
export function depthHistogram(fld){
  if(!fld)return null;
  const ld=fld.leafdepth;
  if(!ld||!ld.length)return null;
  return derive(fld,"depthHist",[ld],()=>{
  let dmin=1e9,dmax=-1e9;
  for(let i=0;i<ld.length;i++){const d=ld[i];if(d<dmin)dmin=d;if(d>dmax)dmax=d;}
  if(dmax<dmin)return null;
  const counts=new Int32Array(dmax-dmin+1);
  for(let i=0;i<ld.length;i++)counts[ld[i]-dmin]++;
  return {dmin,dmax,counts,levels:dmax-dmin+1};});}
function depthColor(d,dmin,dmax){
  const n=(dmax-dmin)+1;
  if(!(n>1))return turbo(0.5);
  return turbo((d-dmin)/(dmax-dmin));}

const _cx=new Float64Array(8), _cy=new Float64Array(8);

export function drawVoxels(view,camera,fld,opts){
  const o=opts||{}, ctx=o.ctx||(view&&view.mctx);
  if(!ctx||!fld||!camera)return null;
  const ox=o.ox||0, oy=o.oy||0, s=o.s==null?1:o.s, k=o.k==null?1:o.k;
  const pr=camera.project;
  const drawCells=o.cells!==false;
  const lw=(o.lineWidth==null?0.7:o.lineWidth)/k;
  const maxCells=o.maxCells==null?200000:o.maxCells;
  const alpha=o.alpha==null?0.55:o.alpha;
  const flat=o.flatColor||"rgba(90,170,225,.28)";
  const stats={mode:"none",leaves:0,drawn:0,dmin:null,dmax:null,hist:null,cuts:0};

  const leaves=fld.leaves;
  // caller-owned path cache: valid while its sig AND the leaf array identity hold
  const cache=(o.cache&&typeof o.cache==="object")?o.cache:null;
  const hit=cache&&cache.sig===o.sig&&cache.leavesFor===(leaves||null)&&cache.paths;
  if(drawCells&&leaves&&leaves.length){
    stats.mode="adaptive"; stats.leaves=leaves.length;
    const hist=depthHistogram(fld);
    stats.hist=hist; if(hist){stats.dmin=hist.dmin;stats.dmax=hist.dmax;}
    let paths, drawn;
    if(hit){paths=cache.paths;drawn=cache.drawn;}
    else{
      const ld=fld.leafdepth, byDepth=(o.depthColored!==false)&&hist&&hist.levels>1&&ld;
      const cb=typeof o.cellColor==="function"?o.cellColor:null;
      paths=new Map();drawn=0;
      const n=Math.min(leaves.length,maxCells);
      for(let i=0;i<n;i++){
        const L=leaves[i]; if(!L)continue;
        const d=ld?ld[i]:0;
        let col;
        if(cb){col=cb(i,L,d); if(col==null)continue;}
        else col=byDepth?_alphaColor(depthColor(d,hist.dmin,hist.dmax),alpha):flat;
        let P=paths.get(col); if(!P){P=new Path2D();paths.set(col,P);}
        // corner index c: bit 4 = x hi, bit 2 = y hi, bit 1 = z hi -- the CUBE_EDGES convention
        for(let c=0;c<8;c++){
          const p=pr((c&4)?L[3]:L[0],(c&2)?L[4]:L[1],(c&1)?L[5]:L[2]);
          _cx[c]=ox+s*p[0]; _cy[c]=oy-s*p[1];}
        for(let e=0;e<12;e++){const a=CUBE_EDGES[e][0],b=CUBE_EDGES[e][1];
          P.moveTo(_cx[a],_cy[a]); P.lineTo(_cx[b],_cy[b]);}
        drawn++;}
      if(cache){cache.sig=o.sig;cache.leavesFor=leaves;cache.paths=paths;cache.drawn=drawn;}}
    stats.drawn=drawn;
    ctx.lineWidth=lw;
    for(const [col,P] of paths){ctx.strokeStyle=col;ctx.stroke(P);}
  }else if(drawCells){
    const segs=voxGridSegs(fld,o.topo,o.metaRes);
    if(segs&&segs.length){
      stats.mode="uniform"; stats.leaves=(fld.res||0)>0?fld.res*fld.res*fld.res:0;
      let P;
      if(hit&&cache.paths instanceof Path2D&&cache.segsFor===segs)P=cache.paths;
      else{
        P=new Path2D();
        for(let i=0;i<segs.length;i+=6){
          const p0=pr(segs[i],segs[i+1],segs[i+2]),p1=pr(segs[i+3],segs[i+4],segs[i+5]);
          P.moveTo(ox+s*p0[0],oy-s*p0[1]);P.lineTo(ox+s*p1[0],oy-s*p1[1]);}
        if(cache){cache.sig=o.sig;cache.leavesFor=null;cache.segsFor=segs;cache.paths=P;cache.drawn=segs.length/6;}}
      ctx.strokeStyle=flat;ctx.lineWidth=lw;ctx.stroke(P);
      stats.drawn=segs.length/6;}
  }

  if(o.cuts&&fld.cuts&&fld.cuts.length>=12){
    const cu=fld.cuts, nq=(cu.length/12)|0;
    const cg=o.cutg!==undefined?o.cutg:(fld.cutg||null);
    stats.cuts=nq;
    stats.cutsGrown=0;
    stats.cutsInsulated=0;   // flag 2: off-grid insulation boxes (field undefined inside)
    if(cg)for(let q=0;q<nq&&q<cg.length;q++){if(cg[q]===2)stats.cutsInsulated++;else if(cg[q])stats.cutsGrown++;}
    const key=new Float64Array(nq), idx=new Array(nq);
    for(let q=0;q<nq;q++){const b=12*q;let z=0;
      for(let c=0;c<4;c++)z+=pr(cu[b+3*c],cu[b+3*c+1],cu[b+3*c+2])[2];
      idx[q]=q;key[q]=z*0.25;}
    idx.sort((a,b)=>key[a]-key[b]);
    const baseFill=o.cutFill||"rgba(255,145,36,.20)", baseStroke=o.cutStroke||"rgba(255,145,36,.90)";
    const grownFill=o.cutFillGrown||"rgba(39,200,216,.20)", grownStroke=o.cutStrokeGrown||"rgba(39,200,216,.92)";
    // Insulation boxes (flag 2): the field is UNDEFINED inside -- neutral grey, not a cut color.
    const insulFill=o.cutFillInsulated||"rgba(150,150,150,.22)", insulStroke=o.cutStrokeInsulated||"rgba(160,168,176,.85)";
    ctx.lineWidth=(o.cutWidth==null?1:o.cutWidth)/k;
    for(let m=0;m<idx.length;m++){const q=idx[m],b=12*q;
      const flag=cg?cg[q]:0;
      ctx.fillStyle=flag===2?insulFill:(flag?grownFill:baseFill);
      ctx.strokeStyle=flag===2?insulStroke:(flag?grownStroke:baseStroke);
      ctx.beginPath();
      for(let c=0;c<4;c++){const p=pr(cu[b+3*c],cu[b+3*c+1],cu[b+3*c+2]);
        const X=ox+s*p[0],Y=oy-s*p[1];
        if(c===0)ctx.moveTo(X,Y);else ctx.lineTo(X,Y);}
      ctx.closePath();ctx.fill();ctx.stroke();}
  }
  return stats;
}

function _alphaColor(css,a){
  if(a>=1)return css;
  return css.startsWith("rgb(")?"rgba("+css.slice(4,-1)+","+a+")":css;}

export function drawDepthLegend(ctx,stats,x,y,opts){
  if(!stats||!stats.hist||stats.hist.levels<1)return 0;
  const o=opts||{}, h=stats.hist, W=o.width==null?96:o.width, rowH=13, pad=6;
  const rows=h.levels, boxH=rows*rowH+pad*2+14;
  ctx.save();
  ctx.fillStyle=o.bg||"rgba(11,14,18,.90)";ctx.strokeStyle=o.line||"#232b35";ctx.lineWidth=1;
  ctx.beginPath();ctx.rect(x+.5,y+.5,W,boxH);ctx.fill();ctx.stroke();
  ctx.font="10px ui-monospace,Menlo,Consolas,monospace";ctx.textAlign="left";
  ctx.fillStyle=o.muted||"#6b7886";
  ctx.fillText(o.title||"leaf depth",x+pad,y+pad+9);
  for(let i=0;i<rows;i++){
    const d=h.dmin+i, ty=y+pad+14+i*rowH;
    ctx.fillStyle=depthColor(d,h.dmin,h.dmax);
    ctx.fillRect(x+pad,ty+2,9,8);
    ctx.fillStyle=o.text||"#c9d3de";
    ctx.fillText(String(d),x+pad+14,ty+10);
    ctx.fillStyle=o.muted||"#6b7886";
    const c=String(h.counts[i]);
    ctx.textAlign="right";ctx.fillText(c,x+W-pad,ty+10);ctx.textAlign="left";}
  ctx.restore();
  return boxH;}

export default {voxGridSegs,voxGridParams,drawVoxels,depthPalette,depthHistogram,depthColor,drawDepthLegend};
