"use strict";
import {M, curField} from "../model.js";
import {settings, turboRGB, errColorRGB, turbo} from "./ramps.js";
import {_cr,_sub,_dot,_sq,_scl,_nz} from "./math.js";

export {settings};   // re-export so callers can reach the threshold state through metrics

export function isReal(c){return c==="blend"||c==="vol"||c==="sd";}
export function isResid(c){return !isReal(c)&&c!=="uvgrad"&&c!=="wzero"&&c!=="density"&&c!=="uvcheck";}   // a viewer-re-derived JOULE residual term

export function voxIds(fld){ if(!fld)return null;
  if(fld.leaves&&fld.cidx){const nT=fld.cidx.length/8,a=new Int32Array(nT);for(let t=0;t<nT;t++)a[t]=fld.cidx[8*t];return a;}
  return fld.fvox; }

function deadVertMask(fd,nV){
  if(!fd||!fd.deadverts||!fd.deadverts.length)return null;
  if(!fd._deadv||fd._deadv.length!==nV){fd._deadv=new Uint8Array(nV);
    for(const v of fd.deadverts)if(v>=0&&v<nV)fd._deadv[v]=1;}
  return fd._deadv;}
function deadTriMask(fd,nT){
  if(!fd||!fd.deadtris||!fd.deadtris.length)return null;
  if(!fd._deadt||fd._deadt.length!==nT){fd._deadt=new Uint8Array(nT);
    for(const t of fd.deadtris)if(t>=0&&t<nT)fd._deadt[t]=1;}
  return fd._deadt;}

export function fieldUVof(tid,U){
  const fd=curField(tid); if(!fd||!U||!fd.vdof||!fd.vw)return null;   // U is sized by THIS frame's snapshot
  const vdof=fd.vdof,vw=fd.vw,nV=vdof.length/8,out=new Float64Array(2*nV);
  const dead=deadVertMask(fd,nV);
  for(let v=0;v<nV;v++){
    if(dead&&dead[v]){out[2*v]=NaN;out[2*v+1]=NaN;continue;}
    let u=0,vv=0;
    for(let l=0;l<8;l++){const d=vdof[8*v+l],w=vw[8*v+l];u+=w*U[2*d];vv+=w*U[2*d+1];}
    out[2*v]=u;out[2*v+1]=vv;}
  return out;}

function _gradUV(fld,U,t){              // grad u, grad v (3-vectors) for triangle t
  const ci=fld.cidx,gm=fld.gmat,gu=[0,0,0],gv=[0,0,0];
  for(let i=0;i<8;i++){const d=ci[8*t+i],uu=U[2*d],uv=U[2*d+1];
    for(let k=0;k<3;k++){const j=gm[24*t+k*8+i];gu[k]+=uu*j;gv[k]+=uv*j;}}
  return [gu,gv];}
export function residualTri(fld,U,t,term){
  const g=_gradUV(fld,U,t),gu=g[0],gv=g[1];
  const n=[fld.nrm[3*t],fld.nrm[3*t+1],fld.nrm[3*t+2]],r=fld.rr[t];
  if(term==="r7")return _sq(_sub(_cr(n,gu),gv))/r;
  if(term==="r8")return _sq(_sub(_cr(gv,n),gu))/r;
  if(term==="ortho"){const d=Math.max(1e-9,Math.sqrt(_sq(gu))*Math.sqrt(_sq(gv)));
    const c=_dot(gu,gv)/d;return c*c;}                       // cos^2 angle(grad u,grad v): 0 = perp (good), 1 = parallel
  if(term==="r10"){const det=_dot(_cr(gu,gv),n);            // relative Jacobian/area deviation
    return Math.abs(det/r-1.0);}                             // 0 = area-true; >=1 = flipped/100%-off
  // R9ab: build orthonormal target frame from the tangent-projected gradients
  const pu=_sub(gu,_scl(n,_dot(gu,n))),pv=_sub(gv,_scl(n,_dot(gv,n)));
  const T1=_nz(pu);let t2=_sub(pv,_scl(T1,_dot(pv,T1)));
  if(Math.hypot(t2[0],t2[1],t2[2])<1e-9)t2=_cr(n,T1);
  const T2=_nz(t2),ts=Math.sqrt(Math.max(0,r));
  let Uf=_scl(T1,ts),Vf=_scl(T2,ts);
  if(_dot(_cr(Uf,Vf),n)<0)Vf=_scl(Vf,-1);
  const Rt=_scl(n,r);                                        // R9Target = r*n
  const R9a=_sub(_cr(gu,Vf),Rt),R9b=_sub(_cr(Uf,gv),Rt);
  const r2=r*r;
  if(term==="r9a")return _sq(R9a)/r2;
  if(term==="r9b")return _sq(R9b)/r2;
  return (_sq(R9a)+_sq(R9b))/r2;}                            // r9ab

// Robust max = 98th percentile. Exact k-th smallest by in-place quickselect over a reused scratch: the same
// value the old boxed Array sort picked, at O(n) instead of O(n log n) with boxing (28 ms -> ~1 ms per frame @150k tris).
let _pctScratch=null;
export function pctScratch(n){if(!_pctScratch||_pctScratch.length<n)_pctScratch=new Float64Array(n);return _pctScratch;}
export function nthSmallest(a,n,k){
  let lo=0,hi=n-1;
  while(hi>lo){const p=a[(lo+hi)>>1];let i=lo,j=hi;
    while(i<=j){while(a[i]<p)i++;while(a[j]>p)j--;if(i<=j){const t=a[i];a[i]=a[j];a[j]=t;i++;j--;}}
    if(k<=j)hi=j;else if(k>=i)lo=i;else break;}
  return a[k];}
export function pct98(a,n){return n?nthSmallest(a,n,Math.min(n-1,Math.floor(n*0.98))):undefined;}

let _rfMemo=null;   // {tid,U,term,res}
export function residualField(tid,U,term){
  const fld=curField(tid);
  if(!fld||!fld.cidx||!fld.gmat||!U)return null;
  if(_rfMemo&&_rfMemo.tid===tid&&_rfMemo.U===U&&_rfMemo.term===term)return _rfMemo.res;
  const nF=fld.rr.length,out=new Float64Array(nF);
  const dead=deadTriMask(fld,nF);   // insulated: zero energy contribution by construction
  for(let t=0;t<nF;t++)out[t]=(dead&&dead[t])?0:residualTri(fld,U,t,term);
  const s=pctScratch(nF);s.set(out);
  const scale=pct98(s,nF)||1e-12;   // robust max (98th pct)
  const res={val:out,scale};_rfMemo={tid,U,term,res};return res;}

let _uvgTopo=null;   // {tid,fvox,F,groups:[{vox,ids,d3}]} -- the voxel->vertex membership + 3D diameters depend on topology only
let _uvgMemo=null;   // {tid,uv,val,scale98}
export function uvgradField(tid,uv,mode){
  const fld=curField(tid), topo=tid!=null?M.topo[tid]:null;
  if(!fld||!fld.fvox||!topo||!uv)return null;
  const F=topo.F,rest=topo.rest,fvox=fld.fvox,nT=F.length/3;
  if(!(_uvgTopo&&_uvgTopo.tid===tid&&_uvgTopo.fvox===fvox&&_uvgTopo.F===F)){
    const vmap=new Map();
    for(let i=0;i<nT;i++){let s=vmap.get(fvox[i]);if(!s){s=new Set();vmap.set(fvox[i],s);}
      s.add(F[3*i]);s.add(F[3*i+1]);s.add(F[3*i+2]);}
    const groups=[];
    for(const kv of vmap){const ids=Int32Array.from(kv[1]);let d3=0;
      for(let a=0;a<ids.length;a++)for(let b=a+1;b<ids.length;b++){const i=ids[a],j=ids[b];
        const q3=Math.hypot(rest[3*i]-rest[3*j],rest[3*i+1]-rest[3*j+1],rest[3*i+2]-rest[3*j+2]);if(q3>d3)d3=q3;}
      groups.push({vox:kv[0],ids,d3});}
    _uvgTopo={tid,fvox,F,groups};_uvgMemo=null;
  }
  if(!(_uvgMemo&&_uvgMemo.tid===tid&&_uvgMemo.uv===uv)){
    const groups=_uvgTopo.groups,vg=new Map(),s=pctScratch(groups.length);
    for(let g=0;g<groups.length;g++){const ids=groups[g].ids;let d2=0;
      for(let a=0;a<ids.length;a++)for(let b=a+1;b<ids.length;b++){const i=ids[a],j=ids[b];
        const q2=Math.hypot(uv[2*i]-uv[2*j],uv[2*i+1]-uv[2*j+1]);if(q2>d2)d2=q2;}
      const r=d2/Math.max(groups[g].d3,1e-12);vg.set(groups[g].vox,r);s[g]=r;}
    const out=new Float64Array(nT);for(let i=0;i<nT;i++)out[i]=vg.get(fvox[i]);
    const scale98=pct98(s,groups.length)||2;
    _uvgMemo={tid,uv,val:out,scale98};
  }
  return {val:_uvgMemo.val, scale: mode==="wzero"?settings.uvgradThr:_uvgMemo.scale98, kind:mode};
}

// TRUE w=0 set: the actual triangles the solver zeroed, streamed as M.wzero[tid] (NOT re-derived). val=1 flagged.
export function wzeroField(tid){
  const topo=tid!=null?M.topo[tid]:null; if(!topo)return null;
  const set=M.wzero&&M.wzero[tid]; const nT=topo.F.length/3; const out=new Float64Array(nT);
  if(set)for(let t=0;t<nT;t++)out[t]=set.has(t)?1:0;   // no streamed set -> all 0 (nothing shown, honest)
  return {val:out, scale:0.5, kind:"wzero", streamed:!!set};
}

let _densMemo=null;
export function densityField(tid,uv){
  const topo=tid!=null?M.topo[tid]:null; if(!topo||!uv)return null;
  if(_densMemo&&_densMemo.tid===tid&&_densMemo.uv===uv)return _densMemo.res;
  const F=topo.F,rest=topo.rest,nT=F.length/3,ra=new Float64Array(nT),ua=new Float64Array(nT);
  let sumR=0,sumU=0;
  for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
    const e1x=rest[3*b]-rest[3*a],e1y=rest[3*b+1]-rest[3*a+1],e1z=rest[3*b+2]-rest[3*a+2];
    const e2x=rest[3*c]-rest[3*a],e2y=rest[3*c+1]-rest[3*a+1],e2z=rest[3*c+2]-rest[3*a+2];
    const cx=e1y*e2z-e1z*e2y,cy=e1z*e2x-e1x*e2z,cz=e1x*e2y-e1y*e2x;
    ra[t]=0.5*Math.hypot(cx,cy,cz);
    ua[t]=0.5*Math.abs((uv[2*b]-uv[2*a])*(uv[2*c+1]-uv[2*a+1])-(uv[2*b+1]-uv[2*a+1])*(uv[2*c]-uv[2*a]));
    sumR+=ra[t];sumU+=ua[t];}
  const mean=sumR>1e-20?sumU/sumR:1,val=new Float64Array(nT),logs=pctScratch(nT);let m=0;
  for(let t=0;t<nT;t++){const v=(ra[t]>1e-20&&mean>0)?(ua[t]/ra[t])/mean:0;val[t]=v;if(v>1e-9)logs[m++]=Math.abs(Math.log2(v));}
  const L=m?pct98(logs,m):1;
  const res={val,scale:Math.max(L,0.25),kind:"density"};_densMemo={tid,uv,res};return res;
}

export function residRGB(r,i,out,o){
  if(r.kind==="uvgrad"){turboRGB(Math.min(1,Math.max(0,(r.val[i]-1)/((r.scale-1)||1e-9))),out,o);return;}
  if(r.kind==="wzero"){if(r.val[i]>=r.scale){out[o]=0.93;out[o+1]=0.20;out[o+2]=0.14;}
    else{out[o]=0.17;out[o+1]=0.19;out[o+2]=0.22;}return;}
  if(r.kind==="density"){const d=r.val[i];
    if(!(d>0)){out[o]=out[o+1]=out[o+2]=0;return;}                 // degenerate -> black
    const t=Math.max(-1,Math.min(1,Math.log2(d)/(r.scale||1)));    // -1 (compressed) .. 0 (1:1) .. +1 (stretched)
    if(t<0){const s=-t;out[o]=1-0.75*s;out[o+1]=1-0.45*s;out[o+2]=1;}  // white -> blue
    else{out[o]=1;out[o+1]=1-0.55*t;out[o+2]=1-0.8*t;}                 // white -> red
    return;}
  errColorRGB(r.val[i],r.scale,out,o);
}

// per-triangle symmetric-Dirichlet energy from rest(3D)+uv(2D); 4 = isometric
export function sdTri(p0,p1,p2,u0,u1,u2){
  const e0=[p1[0]-p0[0],p1[1]-p0[1],p1[2]-p0[2]], e1=[p2[0]-p0[0],p2[1]-p0[1],p2[2]-p0[2]];
  const l=Math.hypot(e0[0],e0[1],e0[2]); if(l<1e-12)return 4;
  const dot=e0[0]*e1[0]+e0[1]*e1[1]+e0[2]*e1[2];
  const cr=Math.hypot(e0[1]*e1[2]-e0[2]*e1[1], e0[2]*e1[0]-e0[0]*e1[2], e0[0]*e1[1]-e0[1]*e1[0]);
  const x2x=dot/l, x2y=cr/l, det=l*x2y; if(det<1e-15)return 4;
  const i00=x2y/det,i01=-x2x/det,i11=l/det;       // inv(Xe), Xe=[[l,x2x],[0,x2y]]
  const U00=u1[0]-u0[0],U01=u2[0]-u0[0],U10=u1[1]-u0[1],U11=u2[1]-u0[1];
  const a=U00*i00+U01*0, b=U00*i01+U01*i11, c=U10*i00+U11*0, d=U10*i01+U11*i11;
  const T=a*a+b*b+c*c+d*d, D=a*d-b*c; if(D<=1e-12)return 999;
  return T+T/(D*D);
}
export function triColor(sd,vp,K){
  if(sd>=998)return "#000";                                   // flipped/degenerate
  if(vp!=null&&K!=null){const blend=(1-K)*vp+K*sd;return turbo((blend-4*K)/(10*K));}
  return turbo((sd-4)/10);
}
export function triColorRGB(sd,vp,K,out,o){
  if(sd>=998){out[o]=out[o+1]=out[o+2]=0;return;}
  if(vp!=null&&K!=null){const blend=(1-K)*vp+K*sd;turboRGB((blend-4*K)/(10*K),out,o);return;}
  turboRGB((sd-4)/10,out,o);}

let _bfMemo=null;   // {uv,vpe,K,res}
export function blendField(F,rest,uv,vpe,K){
  if(!vpe)return null;
  if(_bfMemo&&_bfMemo.uv===uv&&_bfMemo.vpe===vpe&&_bfMemo.K===K)return _bfMemo.res;
  const nF=F.length/3,out=new Float64Array(nF),tmp=pctScratch(nF);let m=0;
  for(let i=0;i<nF;i++){const t=3*i,a=F[t],b=F[t+1],c=F[t+2];
    const sd=sdTri([rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],[rest[3*c],rest[3*c+1],rest[3*c+2]],
                   [uv[2*a],uv[2*a+1]],[uv[2*b],uv[2*b+1]],[uv[2*c],uv[2*c+1]]);
    if(sd>=998){out[i]=-1;continue;}                       // flipped -> black
    const v=(1-K)*vpe[i]+K*Math.max(0,(sd-4)/4); out[i]=v; tmp[m++]=v;}
  const scale=m?(pct98(tmp,m)||1e-12):1e-12;
  const res={val:out,scale};_bfMemo={uv,vpe,K,res};return res;}

let _realMemo=null;   // {kind,vpe,sdpe,comb,res}
export function realField(kind,vpe,sdpe,comb){
  const src = kind==="vol"?vpe : kind==="sd"?sdpe : kind==="blend"?comb : null;
  if(!src) return null;
  if(_realMemo&&_realMemo.kind===kind&&_realMemo.vpe===vpe&&_realMemo.sdpe===sdpe&&_realMemo.comb===comb)return _realMemo.res;
  const nF=src.length,out=new Float64Array(nF),tmp=pctScratch(nF);let m=0;
  for(let i=0;i<nF;i++){
    const v = kind==="sd" ? (src[i]>4?(src[i]-4)/4:0) : src[i];
    out[i]=v; if(isFinite(v))tmp[m++]=v;}
  const scale=m?(pct98(tmp,m)||1e-12):1e-12;
  const res={val:out,scale,kind:"real"};_realMemo={kind,vpe,sdpe,comb,res};return res;}

const _beCache=new WeakMap();
export function boundaryEdges(F){
  const hit=_beCache.get(F); if(hit)return hit;
  const cnt=new Map();
  for(let t=0;t<F.length;t+=3){const v=[F[t],F[t+1],F[t+2]];
    for(let k=0;k<3;k++){const a=v[k],b=v[(k+1)%3],key=a<b?a*1e7+b:b*1e7+a;cnt.set(key,(cnt.get(key)||0)+1);}}
  const out=[];for(let t=0;t<F.length;t+=3){const v=[F[t],F[t+1],F[t+2]];
    for(let k=0;k<3;k++){const a=v[k],b=v[(k+1)%3],key=a<b?a*1e7+b:b*1e7+a;if(cnt.get(key)===1)out.push(a,b);}}
  _beCache.set(F,out); return out;}
