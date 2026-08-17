"use strict";

// ---------- 3-vector helpers ----------
export function _cr(a,b){return [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]];}
export function _sub(a,b){return [a[0]-b[0],a[1]-b[1],a[2]-b[2]];}
export function _dot(a,b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
export function _sq(a){return a[0]*a[0]+a[1]*a[1]+a[2]*a[2];}
export function _scl(a,s){return [a[0]*s,a[1]*s,a[2]*s];}
export function _nz(a){const l=Math.hypot(a[0],a[1],a[2])||1;return [a[0]/l,a[1]/l,a[2]/l];}

export function makeCamera(pitch,yaw){
  const cam={rot:[pitch==null?0.5:pitch, yaw==null?0.6:yaw], pivot:[0,0,0]};
  let _tp=NaN,_ty=NaN,_sa=0,_ca=1,_sb=0,_cb=1;
  const trig=()=>{
    if(cam.rot[0]!==_tp||cam.rot[1]!==_ty){_tp=cam.rot[0];_ty=cam.rot[1];
      _sa=Math.sin(_tp);_ca=Math.cos(_tp);_sb=Math.sin(_ty);_cb=Math.cos(_ty);}
  };
  cam.project=(px,py,pz)=>{
    trig();
    const x=px-cam.pivot[0],y=py-cam.pivot[1],z=pz-cam.pivot[2];
    const x1=_cb*x+_sb*z, z1=-_sb*x+_cb*z;
    return [x1, _ca*y-_sa*z1, _sa*y+_ca*z1];
  };
  cam.matrix=()=>{
    trig();
    return new Float32Array([_cb,_sa*_sb,-_ca*_sb, 0,_ca,_sa, _sb,-_sa*_cb,_ca*_cb]);   // column-major; rows as above
  };
  cam.orbit=(dx,dy)=>{cam.rot[0]=Math.max(-1.55,Math.min(1.55,cam.rot[0]+dy*.01));cam.rot[1]+=dx*.01;};
  cam.setPivot=p=>{cam.pivot[0]=p[0];cam.pivot[1]=p[1];cam.pivot[2]=p[2];};
  return cam;
}

// ---------- bounding boxes ----------
export function bbox2(uv){let mnx=1e30,mny=1e30,mxx=-1e30,mxy=-1e30;
  for(let i=0;i<uv.length;i+=2){const x=uv[i],y=uv[i+1];if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}
  return [mnx,mny,mxx,mxy];}
export function bbox3(p){let mn=[1e30,1e30,1e30],mx=[-1e30,-1e30,-1e30];
  for(let i=0;i<p.length;i+=3)for(let d=0;d<3;d++){const c=p[i+d];if(c<mn[d])mn[d]=c;if(c>mx[d])mx[d]=c;}
  return [mn[0],mn[1],mn[2],mx[0],mx[1],mx[2]];}
export function centroid3(p){const n=p.length/3;let cx=0,cy=0,cz=0;
  for(let i=0;i<p.length;i+=3){cx+=p[i];cy+=p[i+1];cz+=p[i+2];}
  return n?[cx/n,cy/n,cz/n]:[0,0,0];}

export function fitView(bb,w,h,pad,reserve){
  const p=pad==null?28:pad, rv=reserve||0;
  const sw=(bb[2]-bb[0])||1, sh=(bb[3]-bb[1])||1;
  const s=Math.min((w-2*p)/sw,(h-rv-2*p)/sh);
  return {ox:(w-s*sw)/2-s*bb[0], oy:(h-rv-s*sh)/2+s*bb[3], s};
}

// ---------- pan/zoom state ----------
export function makeView(){return {k:1,x:0,y:0};}
export function isFitView(v){return v.k===1&&v.x===0&&v.y===0;}
export function applyWheelZoom(view,e,rect,opts){
  const o=opts||{}, ox=o.originX||0, oy=o.originY||0;
  const kmin=o.min==null?0.2:o.min, kmax=o.max==null?40:o.max;
  const mx=e.clientX-rect.left-ox, my=e.clientY-rect.top-oy;
  const nk=Math.max(kmin,Math.min(kmax,view.k*Math.exp(-e.deltaY*0.0015))), ef=nk/view.k;
  view.x=mx-ef*(mx-view.x); view.y=my-ef*(my-view.y); view.k=nk;
  return view;
}

export function radiusFrom(p,bb){
  const dx=Math.max(Math.abs(bb[0]-p[0]),Math.abs(bb[3]-p[0]));
  const dy=Math.max(Math.abs(bb[1]-p[1]),Math.abs(bb[4]-p[1]));
  const dz=Math.max(Math.abs(bb[2]-p[2]),Math.abs(bb[5]-p[2]));
  return Math.hypot(dx,dy,dz);
}

export function pickMeshAt(items,mx,my,toScreen,maxDist){
  let best=null, bestD=maxDist==null?14:maxDist;
  for(const it of items){
    const p=it.rest; if(!p||!p.length)continue;
    const stride=3*Math.max(1,Math.floor(p.length/3/2000));
    for(let i=0;i+2<p.length;i+=stride){
      const q=toScreen(p[i],p[i+1],p[i+2]);
      const d=Math.hypot(q[0]-mx,q[1]-my);
      if(d<bestD){bestD=d;best=it;}}}
  return best?{item:best,d:bestD}:null;
}

// distance from point (px,py) to segment a-b (all CSS px)
export function distPtSeg(px,py,a,b){const vx=b[0]-a[0],vy=b[1]-a[1],wx=px-a[0],wy=py-a[1];
  const L2=vx*vx+vy*vy||1;let t=(wx*vx+wy*vy)/L2;t=Math.max(0,Math.min(1,t));
  const dx=px-(a[0]+t*vx),dy=py-(a[1]+t*vy);return Math.hypot(dx,dy);}

export function fitCanvas(canvas){const r=canvas.getBoundingClientRect(),dpr=devicePixelRatio||1;
  const bw=Math.round(r.width*dpr),bh=Math.round(r.height*dpr);
  if(canvas.width!==bw||canvas.height!==bh){canvas.width=bw;canvas.height=bh;}
  return {w:r.width,h:r.height,dpr};}
