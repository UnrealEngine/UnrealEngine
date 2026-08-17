"use strict";
import {M} from "../model.js";
import {voxGridParams} from "../components/voxelview.js";
import {PM_NAME} from "../core/ramps.js";

export const cfg={
  gate:"chosen",     // read point: direct @Q | chosen | identity|planar|sdf|skeleton|curvfit | perfect
  field:"Up",        // field to read: Up (read-fit U') | U (energy)
  colorBy:"drift",   // sample coloring: drift | E_total | E_field | E_proj | E_sel_gap | dFit | geom | method
  sdfIter:false,     // ADAPTIVE SDF projection (read mode; reuses baked phi, no extra bake)
  sdfIterA:0.5,      // damping factor a for the DISAGREEMENT branch (smaller = more conservative)
  sdfIterN:8,        // max iterations before giving up
  sdfDisTol:0.25,    // disagreement tolerance t: full one-shot step accepted within t*voxel of the surface
  newtRef:false,     // Newton surface refinement (read mode)
  newtThresh:0.01,   // convergence threshold as a FRACTION of a voxel width
  newtIterN:8,       // max Newton iterations
  newtRes:1024,      // baked surface-atlas texture resolution (per chart)
};

export function buildGridDof(tid){
  const fld=tid!=null?M.field[tid]:null;if(!fld||!fld.fvox||!fld.cidx)return null;
  if(fld._gridDof)return fld._gridDof;
  const res=fld.res,R=res+1,gd=new Int32Array(R*R*R).fill(-1),fvox=fld.fvox,cidx=fld.cidx,nT=fvox.length;
  for(let t=0;t<nT;t++){const vf=fvox[t],i=(vf/(res*res))|0,j=((vf/res)|0)%res,k=vf%res;
    for(let l=0;l<8;l++){const a=(l>>2)&1,b=(l>>1)&1,d=l&1; gd[((i+a)*R+(j+b))*R+(k+d)]=cidx[8*t+l];}}
  fld._gridDof=gd;return gd;}
export function projectField(tid,U,P,srcT,gOv){
  const fld=tid!=null?M.field[tid]:null;
  const g=gOv||voxGridParams(fld,tid!=null?M.topo[tid]:null,M.meta?M.meta.res:null);
  if(!g||!fld||!U)return null;                                    // gOv = explicit grid (frozen islands)
  const gd=buildGridDof(tid),res=g.res,R=res+1;
  const q=[(P[0]-g.pmin[0])*g.s,(P[1]-g.pmin[1])*g.s,(P[2]-g.pmin[2])*g.s];
  for(let d=0;d<3;d++) if(q[d]<0||q[d]>res) return null;          // point escaped the voxel grid -> reject
  if(gd){const ijk=[0,0,0],fr=[0,0,0];let ok=true;
    for(let d=0;d<3;d++){let c=Math.floor(q[d]);if(c<0){c=0;}if(c>res-1){c=res-1;}ijk[d]=c;fr[d]=Math.max(0,Math.min(1,q[d]-c));}
    let u=0,v=0;
    for(let l=0;l<8&&ok;l++){const a=(l>>2)&1,b=(l>>1)&1,d=l&1;
      const dof=gd[((ijk[0]+a)*R+(ijk[1]+b))*R+(ijk[2]+d)];if(dof<0){ok=false;break;}
      const w=(a?fr[0]:1-fr[0])*(b?fr[1]:1-fr[1])*(d?fr[2]:1-fr[2]);u+=w*U[2*dof];v+=w*U[2*dof+1];}
    if(ok)return [u,v];}
  if(srcT==null)return null;                                       // source-voxel extrapolation fallback
  const vf=fld.fvox[srcT],si=(vf/(res*res))|0,sj=((vf/res)|0)%res,sk=vf%res,sfr=[q[0]-si,q[1]-sj,q[2]-sk];
  let u=0,v=0;
  for(let l=0;l<8;l++){const a=(l>>2)&1,b=(l>>1)&1,d=l&1,dof=fld.cidx[8*srcT+l];
    const w=(a?sfr[0]:1-sfr[0])*(b?sfr[1]:1-sfr[1])*(d?sfr[2]:1-sfr[2]);u+=w*U[2*dof];v+=w*U[2*dof+1];}
  return [u,v];}

export function voxTris(fld){ if(fld._voxTris)return fld._voxTris; const m=new Map(),fvox=fld.fvox;
  if(fvox)for(let t=0;t<fvox.length;t++){const vf=fvox[t]; let a=m.get(vf); if(!a){a=[];m.set(vf,a);} a.push(t);}
  fld._voxTris=m; return m; }
export function closestOnTri(P,A,B,C){ const sub=(u,v)=>[u[0]-v[0],u[1]-v[1],u[2]-v[2]],dot=(u,v)=>u[0]*v[0]+u[1]*v[1]+u[2]*v[2];
  const ab=sub(B,A),ac=sub(C,A),ap=sub(P,A),d1=dot(ab,ap),d2=dot(ac,ap);
  const bp=sub(P,B),d3=dot(ab,bp),d4=dot(ac,bp),cp=sub(P,C),d5=dot(ab,cp),d6=dot(ac,cp);
  const va=d3*d6-d5*d4,vb=d5*d2-d1*d6,vc=d1*d4-d3*d2; let v,w;
  if(d1<=0&&d2<=0){v=0;w=0;} else if(d3>=0&&d4<=d3){v=1;w=0;} else if(d6>=0&&d5<=d6){v=0;w=1;}
  else if(vc<=0&&d1>=0&&d3<=0){const dn=d1-d3;v=dn?d1/dn:0;w=0;}
  else if(vb<=0&&d2>=0&&d6<=0){const dn=d2-d6;v=0;w=dn?d2/dn:0;}
  else if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0){const dn=(d4-d3)+(d5-d6),t=dn?(d4-d3)/dn:0;v=1-t;w=t;}
  else{const dn=va+vb+vc;v=vb/dn;w=vc/dn;}
  return {p:[A[0]+v*ab[0]+w*ac[0], A[1]+v*ab[1]+w*ac[1], A[2]+v*ab[2]+w*ac[2]], bary:[1-v-w,v,w]}; }
export function chartGrid(rc){ return {pmin:rc.a.pmin, s:rc.a.gs, res:rc.fld.res}; }
export function candTris(rc,P,full){ const {fld}=rc,res=fld.res,g=chartGrid(rc);
  if(full)return null;   // null = caller iterates all tris
  const vt=voxTris(fld),ijk=[0,0,0];
  if(g.pmin)for(let d=0;d<3;d++){let c=Math.floor((P[d]-g.pmin[d])*g.s);ijk[d]=Math.max(0,Math.min(res-1,c));}
  const cand=[]; for(let di=-1;di<=1;di++)for(let dj=-1;dj<=1;dj++)for(let dk=-1;dk<=1;dk++){
    const i=ijk[0]+di,j=ijk[1]+dj,k=ijk[2]+dk; if(i<0||j<0||k<0||i>=res||j>=res||k>=res)continue;
    const a=vt.get((i*res+j)*res+k); if(a)for(const t of a)cand.push(t);}
  return cand; }
export function closestUV(rc,P,full){ const {topo}=rc,F=topo.F,rest=topo.rest,V=rc.proj.Vtilde;
  let cand=candTris(rc,P,full); if(cand&&!cand.length)cand=null; const nT=cand?cand.length:F.length/3;
  let bf=P,bb=[1,0,0],bt=-1,bd=1e30;
  for(let ii=0;ii<nT;ii++){const t=cand?cand[ii]:ii,a=F[3*t],b=F[3*t+1],c=F[3*t+2];
    const r=closestOnTri(P,[rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],[rest[3*c],rest[3*c+1],rest[3*c+2]]);
    const dd=(r.p[0]-P[0])**2+(r.p[1]-P[1])**2+(r.p[2]-P[2])**2; if(dd<bd){bd=dd;bf=r.p;bb=r.bary;bt=t;}}
  const a=F[3*bt],b=F[3*bt+1],c=F[3*bt+2];
  const uv=[bb[0]*V[2*a]+bb[1]*V[2*b]+bb[2]*V[2*c], bb[0]*V[2*a+1]+bb[1]*V[2*b+1]+bb[2]*V[2*c+1]];
  return {foot:bf,uv,tri:bt,dist:Math.sqrt(bd)}; }
// backward-compat wrapper (returns the closest surface point only).
export function projectToSurface(rc,P){ return closestUV(rc,P,false).foot; }

export function decodeProj(P,buf){ const dv=new DataView(buf);
  const ndof2=dv.getUint32(0,true),ncell=dv.getUint32(4,true),nv2=dv.getUint32(8,true);
  let off=12;
  P.Uprime=new Float32Array(buf,off,ndof2); off+=4*ndof2;
  P.Vtilde=new Float32Array(buf,off,nv2); off+=4*nv2;
  const getVec=()=>{const n=dv.getUint32(off,true);off+=4;const p=[];for(let k=0;k<n;k++){p.push(dv.getFloat32(off,true));off+=4;}return p;};
  P.cells=new Map();
  for(let i=0;i<ncell;i++){ const vf=dv.getInt32(off,true),m=dv.getInt32(off+4,true); off+=8;
    const score=[]; for(let k=0;k<5;k++){score.push(dv.getFloat32(off,true));off+=4;}
    const mp=[]; for(let mm=0;mm<5;mm++)mp.push(getVec());
    P.cells.set(vf,{method:m,score,menuParams:mp}); }
  P.res1=P.res+1; }
// World box [o,o+cw]^3 of a flat cell index on the DECOUPLED cell grid (vf=(ix*ny+iy)*nz+iz).
export function cellBoxOf(P,vf){ const cw=1/P.cellS,pm=P.cellPmin,nz=P.cellN[2],ny=P.cellN[1];
  const k=vf%nz,t=(vf/nz)|0,j=t%ny,i=(t/ny)|0;
  return {o:[pm[0]+i*cw,pm[1]+j*cw,pm[2]+k*cw],cw}; }
export function sdfEval(o,cw,p,Q){ if(!p||p.length<4)return null;
  const cx=p[0]|0,cy=p[1]|0,cz=p[2]|0,ni=[Math.max(1,cx-1),Math.max(1,cy-1),Math.max(1,cz-1)],sub=[0,0,0],loc=[0,0,0];
  for(let d=0;d<3;d++){const f=Math.min(1,Math.max(0,(Q[d]-o[d])/cw)),tt=f*ni[d],s=Math.max(0,Math.min(ni[d]-1,Math.floor(tt)));sub[d]=s;loc[d]=tt-s;}
  const pv=(i,j,k)=>p[3+((i*cy+j)*cz+k)];
  let phi=0,gf=[0,0,0];
  for(let da=0;da<2;da++)for(let db=0;db<2;db++)for(let dc=0;dc<2;dc++){const wx=da?loc[0]:1-loc[0],wy=db?loc[1]:1-loc[1],wz=dc?loc[2]:1-loc[2],sx=da?1:-1,sy=db?1:-1,sz=dc?1:-1;
    const v=pv(sub[0]+da,sub[1]+db,sub[2]+dc);phi+=v*wx*wy*wz;gf[0]+=v*sx*wy*wz;gf[1]+=v*wx*sy*wz;gf[2]+=v*wx*wy*sz;}
  return {phi,grad:[gf[0]*ni[0]/cw,gf[1]*ni[1]/cw,gf[2]*ni[2]/cw]}; }
export function projMethod(method,p,Q,cellO,cw){ switch(method){
  case 0: return Q.slice();
  case 1: {const d=p[0]*Q[0]+p[1]*Q[1]+p[2]*Q[2]-p[3];return [Q[0]-d*p[0],Q[1]-d*p[1],Q[2]-d*p[2]];}
  case 2: {const r=cellO?sdfEval(cellO,cw,p,Q):null;if(!r)return Q.slice();const gn=Math.hypot(r.grad[0],r.grad[1],r.grad[2]);if(gn<=1e-12)return Q.slice();
    return [Q[0]-r.phi*r.grad[0]/gn,Q[1]-r.phi*r.grad[1]/gn,Q[2]-r.phi*r.grad[2]/gn];}
  case 3: {const c=[p[0],p[1],p[2]],ax=[p[3],p[4],p[5]];let s=(Q[0]-c[0])*ax[0]+(Q[1]-c[1])*ax[1]+(Q[2]-c[2])*ax[2];
    s=Math.max(p[6],Math.min(p[7],s));const ft=[c[0]+s*ax[0],c[1]+s*ax[1],c[2]+s*ax[2]],rl=[Q[0]-ft[0],Q[1]-ft[1],Q[2]-ft[2]],rn=Math.hypot(rl[0],rl[1],rl[2])||1,R=p[8];
    return [ft[0]+R*rl[0]/rn,ft[1]+R*rl[1]/rn,ft[2]+R*rl[2]/rn];}
  case 4: {const o=[p[0],p[1],p[2]],e1=[p[3],p[4],p[5]],e2=[p[6],p[7],p[8]],n=[p[9],p[10],p[11]];
    const rl=[Q[0]-o[0],Q[1]-o[1],Q[2]-o[2]],u=rl[0]*e1[0]+rl[1]*e1[1]+rl[2]*e1[2],v=rl[0]*e2[0]+rl[1]*e2[1]+rl[2]*e2[2],w=rl[0]*n[0]+rl[1]*n[1]+rl[2]*n[2];
    const h=p[12]*u*u+p[13]*u*v+p[14]*v*v+p[15]*u+p[16]*v+p[17],hu=2*p[12]*u+p[13]*v+p[15],hv=p[13]*u+2*p[14]*v+p[16];
    const F=w-h,g2=hu*hu+hv*hv+1,st=F/g2,u2=u+st*hu,v2=v+st*hv,w2=w-st;
    return [o[0]+u2*e1[0]+v2*e2[0]+w2*n[0],o[1]+u2*e1[1]+v2*e2[1]+w2*n[1],o[2]+u2*e1[2]+v2*e2[2]+w2*n[2]];}
  default: return Q.slice(); } }
export function sdfProjectIter(rc,Q){ const P=rc.proj; let p=Q.slice();
  for(let it=0;it<cfg.sdfIterN;it++){ const co=cellOf(rc,p); if(!co)break;
    const sp=co.rec.menuParams[2]; if(!sp||sp.length<4)break;                    // landed cell has no inline sdf grid
    const cb=cellBoxOf(P,co.vf),r=sdfEval(cb.o,cb.cw,sp,p); if(!r)break;
    const gn=Math.hypot(r.grad[0],r.grad[1],r.grad[2]); if(gn<=1e-12)break;
    if(Math.abs(r.phi)<0.01*cb.cw)break;                                          // already on the surface
    const gx=r.grad[0]/gn,gy=r.grad[1]/gn,gz=r.grad[2]/gn;
    const full=[p[0]-r.phi*gx,p[1]-r.phi*gy,p[2]-r.phi*gz];                        // full one-shot candidate
    let agree=false; const co1=cellOf(rc,full);                                   // does the field agree at the landing?
    if(co1){ const sp1=co1.rec.menuParams[2]; if(sp1&&sp1.length>=4){ const cb1=cellBoxOf(P,co1.vf),r1=sdfEval(cb1.o,cb1.cw,sp1,full);
      if(r1&&Math.abs(r1.phi)<cfg.sdfDisTol*cb1.cw)agree=true; } }
    if(agree){ p=full; break; }                                                   // clean region -> full step reaches the surface
    p=[p[0]-cfg.sdfIterA*r.phi*gx,p[1]-cfg.sdfIterA*r.phi*gy,p[2]-cfg.sdfIterA*r.phi*gz]; }  // disagreement -> damp, re-dispatch
  return p; }

export function buildSurfTex(rc){ const P=rc.proj; if(!P||!P.Vtilde||!rc.topo||!rc.topo.rest)return null;
  const rest=rc.topo.rest,F=rc.topo.F,nT=F.length/3,nV=rest.length/3,Vt=P.Vtilde,res=cfg.newtRes;
  const vn=new Float32Array(nV*3);                                    // area-weighted rest vertex normals
  for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
    const e1x=rest[3*b]-rest[3*a],e1y=rest[3*b+1]-rest[3*a+1],e1z=rest[3*b+2]-rest[3*a+2];
    const e2x=rest[3*c]-rest[3*a],e2y=rest[3*c+1]-rest[3*a+1],e2z=rest[3*c+2]-rest[3*a+2];
    const nx=e1y*e2z-e1z*e2y,ny=e1z*e2x-e1x*e2z,nz=e1x*e2y-e1y*e2x;   // 2*area*n_hat (area weight is intrinsic)
    for(const v of [a,b,c]){vn[3*v]+=nx;vn[3*v+1]+=ny;vn[3*v+2]+=nz;}}
  for(let v=0;v<nV;v++){const l=Math.hypot(vn[3*v],vn[3*v+1],vn[3*v+2])||1;vn[3*v]/=l;vn[3*v+1]/=l;vn[3*v+2]/=l;}
  let u0=1e30,v0=1e30,u1=-1e30,v1=-1e30;                              // UV AABB (+pad) of this chart
  for(let i=0;i<nV;i++){const u=Vt[2*i],v=Vt[2*i+1];if(u<u0)u0=u;if(u>u1)u1=u;if(v<v0)v0=v;if(v>v1)v1=v;}
  const pad=(u1-u0+v1-v0)*0.01+1e-6;u0-=pad;v0-=pad;u1+=pad;v1+=pad;
  const ue=Math.max(1e-9,u1-u0),ve=Math.max(1e-9,v1-v0);
  const N=new Float32Array(res*res*3),Pp=new Float32Array(res*res*3),cov=new Uint8Array(res*res);
  for(let t=0;t<nT;t++){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];        // rasterize the UV triangle
    const uA=(Vt[2*a]-u0)/ue*res,vA=(Vt[2*a+1]-v0)/ve*res,uB=(Vt[2*b]-u0)/ue*res,vB=(Vt[2*b+1]-v0)/ve*res,uC=(Vt[2*c]-u0)/ue*res,vC=(Vt[2*c+1]-v0)/ve*res;
    const minx=Math.max(0,Math.floor(Math.min(uA,uB,uC))),maxx=Math.min(res-1,Math.ceil(Math.max(uA,uB,uC)));
    const miny=Math.max(0,Math.floor(Math.min(vA,vB,vC))),maxy=Math.min(res-1,Math.ceil(Math.max(vA,vB,vC)));
    const det=(vB-vC)*(uA-uC)+(uC-uB)*(vA-vC); if(Math.abs(det)<1e-12)continue;
    for(let py=miny;py<=maxy;py++)for(let px=minx;px<=maxx;px++){const sx=px+0.5,sy=py+0.5;
      const l1=((vB-vC)*(sx-uC)+(uC-uB)*(sy-vC))/det,l2=((vC-vA)*(sx-uC)+(uA-uC)*(sy-vC))/det,l3=1-l1-l2;
      if(l1<-1e-4||l2<-1e-4||l3<-1e-4)continue; const idx=py*res+px;
      const nx=l1*vn[3*a]+l2*vn[3*b]+l3*vn[3*c],ny=l1*vn[3*a+1]+l2*vn[3*b+1]+l3*vn[3*c+1],nz=l1*vn[3*a+2]+l2*vn[3*b+2]+l3*vn[3*c+2],nl=Math.hypot(nx,ny,nz)||1;
      N[3*idx]=nx/nl;N[3*idx+1]=ny/nl;N[3*idx+2]=nz/nl;
      Pp[3*idx]=l1*rest[3*a]+l2*rest[3*b]+l3*rest[3*c];Pp[3*idx+1]=l1*rest[3*a+1]+l2*rest[3*b+1]+l3*rest[3*c+1];Pp[3*idx+2]=l1*rest[3*a+2]+l2*rest[3*b+2]+l3*rest[3*c+2];
      cov[idx]=1;}}
  return {res,u0,v0,ue,ve,N,P:Pp,cov}; }
// Nearest-texel fetch of the surface atlas at chart-local UV. Returns {n, p} or null (outside / uncovered).
export function sampleSurfTex(T,uv){ if(!T)return null;
  const px=Math.floor((uv[0]-T.u0)/T.ue*T.res),py=Math.floor((uv[1]-T.v0)/T.ve*T.res);
  if(px<0||py<0||px>=T.res||py>=T.res)return null; const idx=py*T.res+px; if(!T.cov[idx])return null;
  return {n:[T.N[3*idx],T.N[3*idx+1],T.N[3*idx+2]],p:[T.P[3*idx],T.P[3*idx+1],T.P[3*idx+2]]}; }
export function newtonRefine(rc,q){ const P=rc.proj; if(!P||P._bs!==2)return q;
  const a=rc.a; if(!a.surfTex||a.surfTex.res!==cfg.newtRes)a.surfTex=buildSurfTex(rc); const T=a.surfTex; if(!T)return q;
  const U=(cfg.field==="Up"&&P.Uprime)?P.Uprime:rc.a.U, thr=cfg.newtThresh*(P.s?1/P.s:1);
  let p=q.slice();
  for(let it=0;it<cfg.newtIterN;it++){ const uv=readByPos(rc,U,p,0), pl=sampleSurfTex(T,uv); if(!pl)break;
    const n=pl.n, sd=n[0]*(p[0]-pl.p[0])+n[1]*(p[1]-pl.p[1])+n[2]*(p[2]-pl.p[2]);   // signed dist to the plane through pl.p
    p=[p[0]-sd*n[0],p[1]-sd*n[1],p[2]-sd*n[2]]; if(Math.abs(sd)<thr)break; }
  return p; }

export function readCell(fld,U,g,srcT,Q){ const res=fld.res,vf=fld.fvox[srcT],si=(vf/(res*res))|0,sj=((vf/res)|0)%res,sk=vf%res;
  const fr=[Math.max(0,Math.min(1,(Q[0]-g.pmin[0])*g.s-si)),Math.max(0,Math.min(1,(Q[1]-g.pmin[1])*g.s-sj)),Math.max(0,Math.min(1,(Q[2]-g.pmin[2])*g.s-sk))];
  let u=0,v=0; for(let l=0;l<8;l++){const a=(l>>2)&1,b=(l>>1)&1,d=l&1,dof=fld.cidx[8*srcT+l],w=(a?fr[0]:1-fr[0])*(b?fr[1]:1-fr[1])*(d?fr[2]:1-fr[2]);u+=w*U[2*dof];v+=w*U[2*dof+1];}
  return [u,v]; }
export const _d2=(p,q)=>Math.hypot(p[0]-q[0],p[1]-q[1]);          // 2D UV distance
export function cellOf(rc,Q){ const P=rc.proj; if(!P||P._bs!==2||!P.cells)return null;
  const pm=P.cellPmin,s=P.cellS,nx=P.cellN[0],ny=P.cellN[1],nz=P.cellN[2],ijk=[0,0,0],nn=[nx,ny,nz];
  for(let d=0;d<3;d++){let c=Math.floor((Q[d]-pm[d])*s);ijk[d]=Math.max(0,Math.min(nn[d]-1,c));}
  const idx=(i,j,k)=>(i*ny+j)*nz+k;
  const r0=P.cells.get(idx(ijk[0],ijk[1],ijk[2])); if(r0)return {vf:idx(ijk[0],ijk[1],ijk[2]),rec:r0};
  for(let rad=1;rad<=2;rad++)for(let di=-rad;di<=rad;di++)for(let dj=-rad;dj<=rad;dj++)for(let dk=-rad;dk<=rad;dk++){
    const i=ijk[0]+di,j=ijk[1]+dj,k=ijk[2]+dk; if(i<0||j<0||k<0||i>=nx||j>=ny||k>=nz)continue;
    const rr=P.cells.get(idx(i,j,k)); if(rr)return {vf:idx(i,j,k),rec:rr}; }
  return null; }
export function repTri(rc,X,fallbackT){ const P=rc.proj,g=chartGrid(rc),ijk=[0,0,0];
  const res=(P&&P.res!=null)?P.res:g.res; if(!(res>0))return fallbackT;
  for(let d=0;d<3;d++){let c=Math.floor((X[d]-g.pmin[d])*g.s);ijk[d]=Math.max(0,Math.min(res-1,c));}
  const arr=voxTris(rc.fld).get((ijk[0]*res+ijk[1])*res+ijk[2]); if(!arr||!arr.length)return fallbackT;
  const F=rc.topo.F,rest=rc.topo.rest; let best=arr[0],bd=1e30;                    // NEAREST tri in the voxel = correct sheet
  for(const t of arr){const a=F[3*t],b=F[3*t+1],c=F[3*t+2];
    const q=closestOnTri(X,[rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],[rest[3*c],rest[3*c+1],rest[3*c+2]]).p;
    const dd=(q[0]-X[0])**2+(q[1]-X[1])**2+(q[2]-X[2])**2; if(dd<bd){bd=dd;best=t;}}
  return best; }
// Trilinear read of field U at X through the corners of the voxel X lands in (by position, not source tri).
export function readByPos(rc,U,X,fallbackT){ return readCell(rc.fld,U,chartGrid(rc),repTri(rc,X,fallbackT),X); }

export function decompose(rc,Q,full){ const a=rc.a,P=rc.proj; if(!P||P._bs!==2||rc.fld._bs!==2)return null;
  const co=cellOf(rc,Q); if(!co)return null; const cell=co.rec;               // cell = where Q LANDS
  const cb=cellBoxOf(P,co.vf);                                                // cell box for the inline sdf read
  const cw=closestUV(rc,Q,full),foot=cw.foot,uvT=cw.uv,ft=cw.tri;
  const readUp=X=>readByPos(rc,P.Uprime,X,ft), readU=X=>readByPos(rc,a.U,X,ft);
  const per=[]; for(let m=0;m<5;m++){ if(!isFinite(cell.score[m])){per.push(null);continue;}
    const qp=(m===2&&cfg.sdfIter)?sdfProjectIter(rc,Q):projMethod(m,cell.menuParams[m],Q,cb.o,cb.cw),ruv=readUp(qp); per.push({qp,uv:ruv,err:_d2(ruv,uvT),bakedScore:cell.score[m]}); }
  let bestM=0,bestE=1e30; for(let m=0;m<5;m++)if(per[m]&&per[m].err<bestE){bestE=per[m].err;bestM=m;}
  const chosen=cell.method, qpC=per[chosen]?per[chosen].qp:foot;
  const readFootUp=readUp(foot);
  const E_field=_d2(readFootUp,uvT);                          // trilinear ceiling (perfect projection)
  const E_total=per[chosen]?per[chosen].err:_d2(readFootUp,uvT);
  const E_proj=per[chosen]?_d2(readUp(qpC),readFootUp):0;     // landing miss in UV
  const geom=per[chosen]?Math.hypot(qpC[0]-foot[0],qpC[1]-foot[1],qpC[2]-foot[2]):0;
  const E_sel_gap=E_total-bestE;
  const dU=_d2(readU(qpC),uvT), dFit=dU-E_total;              // U vs U' at the chosen landing
  const sf=sdfEval(cb.o,cb.cw,cell.menuParams[2],Q);           // phi(Q) from the cell's own inline micro-grid (if any)
  let refined=null;                                            // Newton surface refinement OF the chosen landing
  if(cfg.newtRef){ const rq=newtonRefine(rc,qpC);
    refined={q:rq,uv:readUp(rq),err:_d2(readUp(rq),uvT),geom:Math.hypot(rq[0]-foot[0],rq[1]-foot[1],rq[2]-foot[2])}; }
  const nz=P.cellN[2],ny=P.cellN[1],cvk=co.vf%nz,cvt=(co.vf/nz)|0,cvj=cvt%ny,cvi=(cvt/ny)|0;   // cell grid coords
  return {foot,uvT,cell,per,chosen,bestM,E_field,E_proj,E_total,E_sel_gap,geom,dFit,dU,refined,sdf:sf?sf.phi:null,cellVf:co.vf,cellIjk:[cvi,cvj,cvk]}; }

// The read point for a query under the current gate -- cell picked by WHERE Q LANDS, not a source tri.
export function gateReadPoint(rc,Q){ let base=Q;
  if(cfg.gate==="perfect")base=closestUV(rc,Q,false).foot;
  else if(cfg.gate!=="direct"){ const co=cellOf(rc,Q);
    if(co){ const cell=co.rec; let m=cfg.gate==="chosen"?cell.method:PM_NAME.indexOf(cfg.gate);
      if(m<0||!isFinite(cell.score[m])) m=cell.method;
      if(m===2&&cfg.sdfIter) base=sdfProjectIter(rc,Q);          // damped cross-cell iteration for sdf reads
      else { const cb=cellBoxOf(rc.proj,co.vf); base=projMethod(m,cell.menuParams[m],Q,cb.o,cb.cw); } } }
  return cfg.newtRef?newtonRefine(rc,base):base; }               // Newton surface refinement (post-projection)
// Read the selected field (U' read-fit / U energy) at X by position; fallbackT = a nearby tri (off-grid case).
export function readAtField(rc,X,fallbackT){ return (cfg.field==="Up"&&rc.proj&&rc.proj._bs===2)
    ? readByPos(rc,rc.proj.Uprime,X,fallbackT) : readByPos(rc,rc.a.U,X,fallbackT); }
// Scalar/category for the bulk color-by (via decompose). Returns {v,mi} or null.
export function sampleMetric(rc,sp){ const dc=decompose(rc,sp.P,false); if(!dc)return null;
  const M2={E_total:dc.E_total,E_field:dc.E_field,E_proj:dc.E_proj,E_sel_gap:dc.E_sel_gap,dFit:Math.abs(dc.dFit),geom:dc.geom};
  return {v:(cfg.colorBy in M2)?M2[cfg.colorBy]:0, mi:dc.chosen}; }
