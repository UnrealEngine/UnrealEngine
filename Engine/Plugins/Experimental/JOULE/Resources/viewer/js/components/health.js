"use strict";

export const EDGE={OK:0,BORDER:1,NONMANIFOLD:2,SPLIT:3,UVSEAM:4};
export const TRI={OK:0,DEGEN:1,SLIVER:2};

// The colors the brief fixes, as CSS + float triples (the float form is for a future GL overlay).
export const CLASS_COLORS={
  border:      [0.20,0.70,0.95],
  nonmanifold: [0.95,0.15,0.15],
  split:       [0.85,0.25,0.90],
  sliver:      [0.10,0.95,0.55],
  degen:       [1.00,1.00,1.00],
  tjunction:   [1.00,0.58,0.10],
  bowtie:      [0.95,0.90,0.20],
  uvseam:      [0.55,0.80,0.35],
  orientation: [0.54,0.48,1.00],
  inverted:    [1.00,0.25,0.60],
  pinch:       [0.20,1.00,0.90]
};
export function classCSS(key,a){const c=CLASS_COLORS[key]||[1,1,1];
  return "rgba("+Math.round(255*c[0])+","+Math.round(255*c[1])+","+Math.round(255*c[2])+","+(a==null?1:a)+")";}

export const CLASSES=[
  {key:"border",      label:"border edges",     kind:"edge",  count:"borders"},
  {key:"nonmanifold", label:"non-manifold e.",  kind:"edge",  count:"nonManifoldEdges"},
  {key:"split",       label:"split edges",      kind:"edge",  count:"splits"},
  {key:"uvseam",      label:"uv seams",         kind:"edge",  count:"uvSeams"},
  {key:"orientation", label:"orientation flip", kind:"edge",  count:"orientationFlips"},
  {key:"bowtie",      label:"bowtie verts",     kind:"point", count:"nonManifoldVerts"},
  {key:"pinch",       label:"border pinches",   kind:"point", count:"borderPinches"},
  {key:"tjunction",   label:"t-junctions",      kind:"point", count:"tjunctions"},
  {key:"sliver",      label:"slivers",          kind:"point", count:"slivers"},
  {key:"degen",       label:"degenerate tris",  kind:"point", count:"degens"},
  {key:"inverted",    label:"inverted UV tris", kind:"point", count:"invertedUV"}
];

export const DEFAULTS={sliverAngleDeg:5.0, degenAreaLog:-10, tjunTolRel:1e-4, maxList:20000};

function IntHash3(maxEntries){
  const need=Math.max(8,maxEntries|0);
  let cap=16; while(cap<need*2)cap<<=1;
  const mask=cap-1, slot=new Int32Array(cap).fill(-1);
  const ka=new Int32Array(need),kb=new Int32Array(need),kc=new Int32Array(need);
  let n=0;
  const H=(a,b,c)=>{let h=(Math.imul(a,0x8da6b343)^Math.imul(b,0xd8163841)^Math.imul(c,0xcb1ab31f))>>>0;
    h=(h^(h>>>15))>>>0; return h;};
  return {
    count(){return n;},
    intern(a,b,c){let p=H(a,b,c)&mask;
      for(;;){const j=slot[p];
        if(j<0){if(n>=need)return -1;slot[p]=n;ka[n]=a;kb[n]=b;kc[n]=c;return n++;}
        if(ka[j]===a&&kb[j]===b&&kc[j]===c)return j;
        p=(p+1)&mask;}},
    find(a,b,c){let p=H(a,b,c)&mask;
      for(;;){const j=slot[p];
        if(j<0)return -1;
        if(ka[j]===a&&kb[j]===b&&kc[j]===c)return j;
        p=(p+1)&mask;}}
  };
}

// union-find with path halving, over a preallocated Uint32Array
function ufFind(parent,x){while(parent[x]!==x){parent[x]=parent[parent[x]];x=parent[x];}return x;}
function ufUnion(parent,a,b){a=ufFind(parent,a);b=ufFind(parent,b);if(a!==b)parent[b]=a;return a;}

function asF32(a){
  if(a instanceof Float32Array)return a;
  const out=new Float32Array(a.length);
  for(let i=0;i<a.length;i++)out[i]=a[i];
  return out;}
function asI32(a){
  if(a instanceof Int32Array||a instanceof Uint32Array)return a;
  const out=new Int32Array(a.length);
  for(let i=0;i<a.length;i++)out[i]=a[i];
  return out;}

function buildStructure(mesh){
  const pos=asF32(mesh.rest), F=asI32(mesh.F);
  let uv=mesh.uv?asF32(mesh.uv):null;
  const nVerts=(pos.length/3)|0;
  if(uv&&uv.length<2*nVerts)uv=null;
  const nV=pos.length/3|0, nT=F.length/3|0;
  const bits=new Uint32Array(pos.buffer,pos.byteOffset,pos.length);

  // ---- weld: id = the FIRST vertex index carrying that exact position ----
  const ph=IntHash3(nV||1), first=new Uint32Array(nV||1), weld=new Uint32Array(nV||1);
  for(let i=0;i<nV;i++){
    const before=ph.count();
    const id=ph.intern(bits[3*i]|0,bits[3*i+1]|0,bits[3*i+2]|0);
    if(ph.count()>before)first[id]=i;
    weld[i]=first[id];}
  const nWelded=ph.count();

  // ---- edges over WELDED endpoints ----
  const maxE=Math.max(1,3*nT);
  const eh=IntHash3(maxE);
  const eA=new Uint32Array(maxE), eB=new Uint32Array(maxE), eCount=new Uint32Array(maxE);
  const eF0=new Int32Array(maxE).fill(-1), eK0=new Int32Array(maxE).fill(-1);
  const eF1=new Int32Array(maxE).fill(-1), eK1=new Int32Array(maxE).fill(-1);
  const eD0=new Int8Array(maxE), eD1=new Int8Array(maxE);
  const rLo0=new Int32Array(maxE).fill(-1), rHi0=new Int32Array(maxE).fill(-1);
  const rLo1=new Int32Array(maxE).fill(-1), rHi1=new Int32Array(maxE).fill(-1);
  let nE=0, selfEdges=0;
  for(let f=0;f<nT;f++){const t=3*f;
    for(let k=0;k<3;k++){
      const ra=F[t+k], rb=F[t+(k+1)%3];
      const wa=weld[ra], wb=weld[rb];
      if(wa===wb){selfEdges++;continue;}                  // collapsed by the weld: not an edge
      const up=wa<wb, lo=up?wa:wb, hi=up?wb:wa;
      const rl=up?ra:rb, rh=up?rb:ra;
      const id=eh.intern(lo,hi,0); if(id<0)continue;
      if(id>=nE){nE=id+1;eA[id]=lo;eB[id]=hi;}
      const c=eCount[id]++;
      if(c===0){eF0[id]=f;eK0[id]=k;eD0[id]=up?1:-1;rLo0[id]=rl;rHi0[id]=rh;}
      else if(c===1){eF1[id]=f;eK1[id]=k;eD1[id]=up?1:-1;rLo1[id]=rl;rHi1[id]=rh;}
    }}

  const cls=new Uint8Array(nE);
  let borders=0,nmEdges=0,splits=0,uvSeams=0,flips=0;
  const uvDiff=(i,j)=>uv?(uv[2*i]!==uv[2*j]||uv[2*i+1]!==uv[2*j+1]):false;
  for(let e=0;e<nE;e++){
    const c=eCount[e];
    if(c===1){cls[e]=EDGE.BORDER;borders++;continue;}
    if(c>2){cls[e]=EDGE.NONMANIFOLD;nmEdges++;continue;}
    if(eD0[e]===eD1[e])flips++;                            // both faces traverse lo->hi (or both hi->lo)
    if(rLo0[e]!==rLo1[e]||rHi0[e]!==rHi1[e]){
      if(uvDiff(rLo0[e],rLo1[e])||uvDiff(rHi0[e],rHi1[e])){cls[e]=EDGE.UVSEAM;uvSeams++;}
      else{cls[e]=EDGE.SPLIT;splits++;}}
  }

  const bDeg=new Uint32Array(nV||1), bParent=new Uint32Array(nV||1);
  for(let i=0;i<nV;i++)bParent[i]=i;
  for(let e=0;e<nE;e++){
    if(cls[e]!==EDGE.BORDER)continue;
    bDeg[eA[e]]++;bDeg[eB[e]]++;
    ufUnion(bParent,eA[e],eB[e]);}
  let boundaryLoops=0;
  {const seenB=new Uint8Array(nV||1);
   for(let i=0;i<nV;i++){if(!bDeg[i])continue;const r=ufFind(bParent,i);
     if(!seenB[r]){seenB[r]=1;boundaryLoops++;}}}
  const pinches=[];
  for(let i=0;i<nV;i++)if(bDeg[i]>2)pinches.push(i);

  let triUVSigned=null, inverted=[], invertedFlipped=false;
  if(uv&&uv.length>=2*nV){
    triUVSigned=new Float64Array(nT);
    let neg=0,pos2=0;
    for(let f=0;f<nT;f++){const t=3*f,a=2*F[t],b=2*F[t+1],c=2*F[t+2];
      const s=0.5*((uv[b]-uv[a])*(uv[c+1]-uv[a+1])-(uv[c]-uv[a])*(uv[b+1]-uv[a+1]));
      triUVSigned[f]=s; if(s<0)neg++; else if(s>0)pos2++;}
    invertedFlipped=neg>pos2;
    const want=invertedFlipped?1:-1;
    for(let f=0;f<nT;f++){const s=triUVSigned[f];
      if(s!==0&&(s<0?-1:1)===want&&inverted.length<DEFAULTS.maxList)inverted.push(f);}}

  // ---- connected components over WELDED ids (the true geometric component count) ----
  const parent=new Uint32Array(nV||1);
  for(let i=0;i<nV;i++)parent[i]=i;
  const referenced=new Uint8Array(nV||1);
  for(let f=0;f<nT;f++){const t=3*f,a=weld[F[t]],b=weld[F[t+1]],c=weld[F[t+2]];
    referenced[a]=referenced[b]=referenced[c]=1;
    ufUnion(parent,a,b);ufUnion(parent,a,c);}
  let components=0,isolated=0;
  const seenRoot=new Uint8Array(nV||1);
  for(let i=0;i<nV;i++){
    if(weld[i]!==i)continue;                               // count each POSITION once
    if(!referenced[i]){isolated++;continue;}
    const r=ufFind(parent,i);
    if(!seenRoot[r]){seenRoot[r]=1;components++;}}

  // ---- incident-corner CSR over welded ids (bowtie test + anything else that needs a fan) ----
  const cStart=new Uint32Array(nV+2);
  for(let f=0;f<nT;f++){const t=3*f;for(let k=0;k<3;k++)cStart[weld[F[t+k]]+1]++;}
  for(let i=0;i<nV+1;i++)cStart[i+1]+=cStart[i];
  const cFace=new Int32Array(Math.max(1,3*nT)), cCorner=new Int8Array(Math.max(1,3*nT));
  const fill=new Uint32Array(nV+1);
  for(let f=0;f<nT;f++){const t=3*f;for(let k=0;k<3;k++){const w=weld[F[t+k]];
    const p=cStart[w]+fill[w]++;cFace[p]=f;cCorner[p]=k;}}

  // ---- bowties: fans at a welded vertex that never meet across an incident edge ----
  const stamp=new Int32Array(nV||1), firstFor=new Int32Array(nV||1);
  let local=new Int32Array(64);
  const bowties=[];
  for(let w=0;w<nV;w++){
    const s=cStart[w], n=cStart[w+1]-s;
    if(n<2)continue;
    if(local.length<n)local=new Int32Array(1<<Math.ceil(Math.log2(n+1)));
    for(let i=0;i<n;i++)local[i]=i;
    for(let i=0;i<n;i++){
      const f=cFace[s+i],k=cCorner[s+i],t=3*f;
      for(let d=1;d<=2;d++){                               // the two edges of f incident to w
        const nb=weld[F[t+(k+d)%3]];
        if(nb===w)continue;
        if(stamp[nb]===w+1){                               // another corner here already used this edge
          let a=i;while(local[a]!==a)a=local[a]=local[local[a]];
          let b=firstFor[nb];while(local[b]!==b)b=local[b]=local[local[b]];
          if(a!==b)local[b]=a;
        }else{stamp[nb]=w+1;firstFor[nb]=i;}}}
    let fans=0;
    for(let i=0;i<n;i++){let a=i;while(local[a]!==a)a=local[a];if(a===i)fans++;}
    if(fans>1)bowties.push(w);}

  // ---- geometric scale: r = half the bbox diagonal, the reference every tolerance is relative to ----
  let bmin=[1e30,1e30,1e30],bmax=[-1e30,-1e30,-1e30];
  for(let i=0;i<pos.length;i+=3)for(let d=0;d<3;d++){const c=pos[i+d];if(c<bmin[d])bmin[d]=c;if(c>bmax[d])bmax[d]=c;}
  if(nV===0){bmin=[0,0,0];bmax=[0,0,0];}
  const diag=Math.hypot(bmax[0]-bmin[0],bmax[1]-bmin[1],bmax[2]-bmin[2]);
  const r=Math.max(0.5*diag,1e-12);

  return {pos,F,uv,nV,nT,nWelded,weld,referenced,
          edges:{n:nE,a:eA,b:eB,count:eCount,f0:eF0,k0:eK0,f1:eF1,k1:eK1,cls},
          borders,nmEdges,splits,uvSeams,flips,selfEdges,components,isolated,bowties,
          boundaryLoops,pinches,triUVSigned,inverted,invertedFlipped,
          bmin,bmax,r};
}

function runQuality(S,res,sliverAngleDeg,degenAreaLog){
  const {pos,F,nT,r}=S;
  const areaEps=Math.pow(10,degenAreaLog)*r*r;
  const angleEps=sliverAngleDeg*Math.PI/180;
  const area=res.tri.area, minAng=res.tri.minAngle, cls=res.tri.cls;
  let slivers=0,degens=0;
  for(let f=0;f<nT;f++){
    const t=3*f,i0=3*F[t],i1=3*F[t+1],i2=3*F[t+2];
    const x0=pos[i0],y0=pos[i0+1],z0=pos[i0+2];
    const ax=pos[i1]-x0, ay=pos[i1+1]-y0, az=pos[i1+2]-z0;
    const bx=pos[i2]-x0, by=pos[i2+1]-y0, bz=pos[i2+2]-z0;
    const cx=ay*bz-az*by, cy=az*bx-ax*bz, cz=ax*by-ay*bx;
    const A=0.5*Math.hypot(cx,cy,cz);
    area[f]=A;
    if(A<=areaEps){cls[f]=TRI.DEGEN;minAng[f]=0;degens++;continue;}
    // corner angle via atan2(|cross|,dot): stable at both ends, unlike acos of a normalized dot
    let mn=Infinity;
    for(let k=0;k<3;k++){
      const p=3*F[t+k],q=3*F[t+(k+1)%3],s=3*F[t+(k+2)%3];
      const ux=pos[q]-pos[p],uy=pos[q+1]-pos[p+1],uz=pos[q+2]-pos[p+2];
      const vx=pos[s]-pos[p],vy=pos[s+1]-pos[p+1],vz=pos[s+2]-pos[p+2];
      const kx=uy*vz-uz*vy,ky=uz*vx-ux*vz,kz=ux*vy-uy*vx;
      const ang=Math.atan2(Math.hypot(kx,ky,kz),ux*vx+uy*vy+uz*vz);
      if(ang<mn)mn=ang;}
    minAng[f]=mn;
    if(mn<angleEps){cls[f]=TRI.SLIVER;slivers++;}          // mutually exclusive with DEGEN by construction
    else cls[f]=TRI.OK;}
  return {slivers,degens};
}

function runTJunctions(S,res,tolRel,maxList){
  const {pos,weld,referenced,edges,nV,r}=S;
  const nE=edges.n;
  const out=[];
  res.tjunctionSkipped=0;
  res.tjunctionTotal=0;
  if(!nE||!nV)return out;
  const tol=Math.max(tolRel*r,1e-30);

  // reps = referenced welded representatives (one per distinct occupied position)
  let nRep=0;
  for(let i=0;i<nV;i++)if(weld[i]===i&&referenced[i])nRep++;
  if(!nRep)return out;
  const rep=new Uint32Array(nRep);
  {let m=0;for(let i=0;i<nV;i++)if(weld[i]===i&&referenced[i])rep[m++]=i;}

  // cell size ~ mean welded-edge length
  let sum=0,cnt=0;
  for(let e=0;e<nE;e++){const a=3*edges.a[e],b=3*edges.b[e];
    sum+=Math.hypot(pos[b]-pos[a],pos[b+1]-pos[a+1],pos[b+2]-pos[a+2]);cnt++;}
  const cell=(cnt&&sum>0)?Math.max(sum/cnt,1e-20):Math.max(r*1e-2,1e-20);
  const inv=1/cell, ox=S.bmin[0], oy=S.bmin[1], oz=S.bmin[2];
  const CI=v=>Math.floor((pos[3*v  ]-ox)*inv)|0;
  const CJ=v=>Math.floor((pos[3*v+1]-oy)*inv)|0;
  const CK=v=>Math.floor((pos[3*v+2]-oz)*inv)|0;

  // hashed cell -> CSR of rep indices (one cell per vertex, so the build is two counting passes)
  const gh=IntHash3(nRep);
  const cellOf=new Int32Array(nRep);
  for(let m=0;m<nRep;m++)cellOf[m]=gh.intern(CI(rep[m]),CJ(rep[m]),CK(rep[m]));
  const nCell=gh.count();
  const start=new Uint32Array(nCell+1);
  for(let m=0;m<nRep;m++)start[cellOf[m]+1]++;
  for(let c=0;c<nCell;c++)start[c+1]+=start[c];
  const items=new Uint32Array(nRep), fill=new Uint32Array(nCell);
  for(let m=0;m<nRep;m++){const c=cellOf[m];items[start[c]+fill[c]++]=rep[m];}

  const seen=new Int32Array(nV);                            // seen[v]===e+1 -> this edge already tested v
  const CELL_BUDGET=1<<20;                                  // safety net; a sane lattice never reaches it
  for(let e=0;e<nE;e++){
    const va=edges.a[e], vb=edges.b[e], ia=3*va, ib=3*vb;
    const Ax=pos[ia],Ay=pos[ia+1],Az=pos[ia+2];
    const ABx=pos[ib]-Ax,ABy=pos[ib+1]-Ay,ABz=pos[ib+2]-Az;
    const L2=ABx*ABx+ABy*ABy+ABz*ABz;
    if(L2<=0)continue;
    const L=Math.sqrt(L2);
    // parameter guard: exclude a tol-sized ball at each end, so "strictly inside" means strictly
    const teps=Math.min(0.25,Math.max(1e-9,tol/L));
    const K=Math.max(1,Math.ceil(L/(2*cell)));
    let budget=CELL_BUDGET;
    for(let sIdx=0;sIdx<K&&budget>0;sIdx++){
      const t0=sIdx/K,t1=(sIdx+1)/K;
      const p0x=Ax+ABx*t0,p0y=Ay+ABy*t0,p0z=Az+ABz*t0;
      const p1x=Ax+ABx*t1,p1y=Ay+ABy*t1,p1z=Az+ABz*t1;
      const i0=Math.floor((Math.min(p0x,p1x)-tol-ox)*inv)|0, i1=Math.floor((Math.max(p0x,p1x)+tol-ox)*inv)|0;
      const j0=Math.floor((Math.min(p0y,p1y)-tol-oy)*inv)|0, j1=Math.floor((Math.max(p0y,p1y)+tol-oy)*inv)|0;
      const k0=Math.floor((Math.min(p0z,p1z)-tol-oz)*inv)|0, k1=Math.floor((Math.max(p0z,p1z)+tol-oz)*inv)|0;
      for(let i=i0;i<=i1&&budget>0;i++)for(let j=j0;j<=j1&&budget>0;j++)for(let k=k0;k<=k1&&budget>0;k++){
        budget--;
        const c=gh.find(i,j,k); if(c<0)continue;
        for(let m=start[c];m<start[c+1];m++){
          const v=items[m];
          if(v===va||v===vb)continue;                       // endpoint by WELD id, never by distance
          if(seen[v]===e+1)continue; seen[v]=e+1;
          const px=pos[3*v]-Ax,py=pos[3*v+1]-Ay,pz=pos[3*v+2]-Az;
          const t=(px*ABx+py*ABy+pz*ABz)/L2;
          if(t<=teps||t>=1-teps)continue;                   // strictly interior
          const dx=px-ABx*t,dy=py-ABy*t,dz=pz-ABz*t;
          if(dx*dx+dy*dy+dz*dz<tol*tol){
            res.tjunctionTotal++;                           // TRUE count; the list below is capped
            if(out.length<2*maxList)out.push(v,e);}}}}
    if(budget<=0)res.tjunctionSkipped++;}
  return out;
}

const _cache=new WeakMap();

export function analyzeMesh(mesh,opts){
  if(!mesh||!mesh.rest||!mesh.F)return null;
  const o=opts||{};
  let ent=_cache.get(mesh);
  if(ent&&(ent.rest!==mesh.rest||ent.Fsrc!==mesh.F||ent.uvsrc!==(mesh.uv||null)))ent=null;
  if(!ent){
    const S=buildStructure(mesh);
    const res=_makeResult(S,mesh);
    ent={rest:mesh.rest,Fsrc:mesh.F,uvsrc:mesh.uv||null,S,res};
    _cache.set(mesh,ent);}
  return ent.res.recompute(o);
}
// Drop a cached analysis (e.g. the caller mutated the mesh in place).
export function clearCache(mesh){_cache.delete(mesh);}

function _makeResult(S,mesh){
  const nT=S.nT;
  const res={
    mesh, rest:S.pos, F:S.F, uv:S.uv,
    nV:S.nV, nT:S.nT, nWelded:S.nWelded,
    weld:S.weld, edges:S.edges, perEdgeClass:S.edges.cls,
    r:S.r, bbox:[S.bmin[0],S.bmin[1],S.bmin[2],S.bmax[0],S.bmax[1],S.bmax[2]],
    tri:{area:new Float64Array(nT),minAngle:new Float64Array(nT),cls:new Uint8Array(nT),
         uvSigned:S.triUVSigned},
    invertedFlipped:S.invertedFlipped,     // true = the atlas itself is wound negative
    thresholds:{sliverAngleDeg:null,degenAreaLog:null,tjunTolRel:null,maxList:DEFAULTS.maxList},
    counts:{components:S.components, borders:S.borders, nonManifoldEdges:S.nmEdges,
            nonManifoldVerts:S.bowties.length, splits:S.splits, uvSeams:S.uvSeams,
            orientationFlips:S.flips, isolatedVerts:S.isolated, selfEdges:S.selfEdges,
            edges:S.edges.n, slivers:0, degens:0, tjunctions:0,
            boundaryLoops:S.boundaryLoops, borderPinches:S.pinches.length,
            invertedUV:S.inverted.length,
            watertight:S.borders===0&&S.nmEdges===0},
    lists:{},
    tjunctionSkipped:0
  };
  // edge-class lists + the bowtie list are structural: built once, capped for the overlay's sake.
  const cap=DEFAULTS.maxList;
  res.lists.border=_edgeList(S,EDGE.BORDER,cap);
  res.lists.nonmanifold=_edgeList(S,EDGE.NONMANIFOLD,cap);
  res.lists.split=_edgeList(S,EDGE.SPLIT,cap);
  res.lists.uvseam=_edgeList(S,EDGE.UVSEAM,cap);
  res.lists.orientation=_flipList(S,cap);
  res.lists.bowtie=Uint32Array.from(S.bowties.slice(0,cap));
  res.lists.pinch=Uint32Array.from(S.pinches.slice(0,cap));
  res.lists.inverted=Uint32Array.from(S.inverted.slice(0,cap));
  res.recompute=o=>{
    const sa=o&&o.sliverAngleDeg!=null?+o.sliverAngleDeg:(res.thresholds.sliverAngleDeg!=null?res.thresholds.sliverAngleDeg:DEFAULTS.sliverAngleDeg);
    const dl=o&&o.degenAreaLog!=null?+o.degenAreaLog:(res.thresholds.degenAreaLog!=null?res.thresholds.degenAreaLog:DEFAULTS.degenAreaLog);
    const tt=o&&o.tjunTolRel!=null?+o.tjunTolRel:(res.thresholds.tjunTolRel!=null?res.thresholds.tjunTolRel:DEFAULTS.tjunTolRel);
    const ml=o&&o.maxList!=null?(o.maxList|0):res.thresholds.maxList;
    const mlChanged=ml!==res.thresholds.maxList;
    if(sa!==res.thresholds.sliverAngleDeg||dl!==res.thresholds.degenAreaLog||mlChanged){
      if(sa!==res.thresholds.sliverAngleDeg||dl!==res.thresholds.degenAreaLog){
        const q=runQuality(S,res,sa,dl);
        res.counts.slivers=q.slivers;res.counts.degens=q.degens;}
      res.lists.sliver=_triList(res,TRI.SLIVER,ml);          // re-cap on maxList change too
      res.lists.degen=_triList(res,TRI.DEGEN,ml);
      res.thresholds.sliverAngleDeg=sa;res.thresholds.degenAreaLog=dl;}
    if(tt!==res.thresholds.tjunTolRel||mlChanged){
      const tj=runTJunctions(S,res,tt,ml);
      res.lists.tjunction=Uint32Array.from(tj);              // flat [vert, edge, vert, edge, ...]
      res.counts.tjunctions=res.tjunctionTotal;              // TRUE count, not min(count, cap)
      res.thresholds.tjunTolRel=tt;}
    res.thresholds.maxList=ml;
    return res;};
  return res;
}
function _edgeList(S,klass,cap){const cls=S.edges.cls;let n=0;
  for(let e=0;e<S.edges.n&&n<cap;e++)if(cls[e]===klass)n++;
  const out=new Uint32Array(n);let m=0;
  for(let e=0;e<S.edges.n&&m<n;e++)if(cls[e]===klass)out[m++]=e;
  return out;}
function _flipList(S,cap){const E=S.edges;let n=0;
  for(let e=0;e<E.n&&n<cap;e++)if(E.count[e]===2&&E.cls[e]!==EDGE.NONMANIFOLD&&_flip(S,e))n++;
  const out=new Uint32Array(n);let m=0;
  for(let e=0;e<E.n&&m<n;e++)if(E.count[e]===2&&E.cls[e]!==EDGE.NONMANIFOLD&&_flip(S,e))out[m++]=e;
  return out;}
// the two faces traverse the edge the SAME way -> their winding disagrees across it
function _flip(S,e){const F=S.F,W=S.weld,E=S.edges;
  const f0=E.f0[e],k0=E.k0[e],f1=E.f1[e],k1=E.k1[e];
  if(f0<0||f1<0)return false;
  const d0=W[F[3*f0+k0]]<W[F[3*f0+(k0+1)%3]]?1:-1;
  const d1=W[F[3*f1+k1]]<W[F[3*f1+(k1+1)%3]]?1:-1;
  return d0===d1;}
function _triList(res,klass,cap){const cls=res.tri.cls;let n=0;
  for(let f=0;f<res.nT&&n<cap;f++)if(cls[f]===klass)n++;
  const out=new Uint32Array(n);let m=0;
  for(let f=0;f<res.nT&&m<n;f++)if(cls[f]===klass)out[m++]=f;
  return out;}

export function overlaySegs(result,kind,maxSegs){
  if(!result)return new Float32Array(0);
  const P=result.rest, E=result.edges, cap=maxSegs==null?result.thresholds.maxList:maxSegs;
  let ids=null, stride=1;
  if(kind==="tjunction"){ids=result.lists.tjunction;stride=2;}
  else ids=result.lists[kind];
  if(!ids||!ids.length)return new Float32Array(0);
  const n=Math.min(cap,(ids.length/stride)|0);
  const out=new Float32Array(6*n);
  for(let m=0;m<n;m++){
    const e=stride===2?ids[2*m+1]:ids[m];
    const a=3*E.a[e], b=3*E.b[e], o=6*m;
    out[o]=P[a];out[o+1]=P[a+1];out[o+2]=P[a+2];
    out[o+3]=P[b];out[o+4]=P[b+1];out[o+5]=P[b+2];}
  return out;}

export function markers(result,kind,maxPts){
  if(!result)return new Float32Array(0);
  const P=result.rest, F=result.F, cap=maxPts==null?2000:maxPts;
  if(kind==="sliver"||kind==="degen"||kind==="inverted"){
    const ids=result.lists[kind]; if(!ids||!ids.length)return new Float32Array(0);
    const n=Math.min(cap,ids.length), out=new Float32Array(3*n);
    for(let m=0;m<n;m++){const t=3*ids[m],a=3*F[t],b=3*F[t+1],c=3*F[t+2],o=3*m;
      out[o]=(P[a]+P[b]+P[c])/3;out[o+1]=(P[a+1]+P[b+1]+P[c+1])/3;out[o+2]=(P[a+2]+P[b+2]+P[c+2])/3;}
    return out;}
  if(kind==="tjunction"){
    const ids=result.lists.tjunction; if(!ids||!ids.length)return new Float32Array(0);
    const n=Math.min(cap,(ids.length/2)|0), out=new Float32Array(3*n);
    for(let m=0;m<n;m++){const v=3*ids[2*m],o=3*m;out[o]=P[v];out[o+1]=P[v+1];out[o+2]=P[v+2];}
    return out;}
  if(kind==="bowtie"||kind==="pinch"){
    const ids=result.lists[kind]; if(!ids||!ids.length)return new Float32Array(0);
    const n=Math.min(cap,ids.length), out=new Float32Array(3*n);
    for(let m=0;m<n;m++){const v=3*ids[m],o=3*m;out[o]=P[v];out[o+1]=P[v+1];out[o+2]=P[v+2];}
    return out;}
  return new Float32Array(0);}

export default {analyzeMesh,overlaySegs,markers,clearCache,CLASSES,CLASS_COLORS,classCSS,EDGE,TRI,DEFAULTS};
