"use strict";
import {derive} from "../core/derived.js";

export function gridRoot(grid){
  if(!grid)return {root:0,fineW:1,latticeDepth:0,rootConsistent:true};
  return derive(grid,"root",[grid.leafBox||null,grid.leafDepth||null],()=>gridRootOf(grid));}
function gridRootOf(grid){
  const lb=grid.leafBox, ld=grid.leafDepth;
  const latticeDepth=grid.latticeDepth|0;
  let root=0, consistent=true;
  if(lb&&lb.length&&ld&&ld.length){
    root=(lb[0][3]-lb[0][0])*Math.pow(2,ld[0]);
    const nChk=Math.min(lb.length,ld.length);
    for(let i=1;i<nChk;i++){
      const r=(lb[i][3]-lb[i][0])*Math.pow(2,ld[i]);
      if(Math.abs(r-root)>1e-6*Math.max(root,1e-12)){consistent=false;break;}}}
  const fineW=root>0?root/Math.pow(2,latticeDepth):1;
  return {root,fineW,latticeDepth,rootConsistent:consistent};}

export function cutRects(faces,root,pmin){
  const n=faces?faces.length:0;
  const ax=new Int32Array(n), b1=new Int32Array(n), b2=new Int32Array(n);
  const p=new Float64Array(n), lo1=new Float64Array(n), hi1=new Float64Array(n),
        lo2=new Float64Array(n), hi2=new Float64Array(n);
  for(let q=0;q<n;q++){
    const c=faces[q], w=root/Math.pow(2,c.d), a=c.ax|0, u=(a+1)%3, v=(a+2)%3;
    ax[q]=a;b1[q]=u;b2[q]=v;
    p[q]=pmin[a]+c.i[a]*w;
    lo1[q]=pmin[u]+c.i[u]*w; hi1[q]=lo1[q]+w;
    lo2[q]=pmin[v]+c.i[v]*w; hi2[q]=lo2[q]+w;}
  return {n,ax,b1,b2,p,lo1,hi1,lo2,hi2};}

export function cutQuads(faces,root,pmin){
  const n=faces?faces.length:0, out=new Float64Array(12*n);
  for(let q=0;q<n;q++){
    const c=faces[q], w=root/Math.pow(2,c.d), a=c.ax|0, u=(a+1)%3, v=(a+2)%3;
    const pa=pmin[a]+c.i[a]*w, l1=pmin[u]+c.i[u]*w, l2=pmin[v]+c.i[v]*w;
    const uv=[[0,0],[1,0],[1,1],[0,1]];
    for(let k=0;k<4;k++){const b=12*q+3*k;
      out[b+a]=pa; out[b+u]=l1+uv[k][0]*w; out[b+v]=l2+uv[k][1]*w;}}
  return out;}

export function leafCutDist(grid,rects,maxDist){
  const lb=grid&&grid.leafBox;
  const nL=lb?lb.length:0, out=new Float64Array(nL);
  if(!nL)return out;
  if(!rects||!rects.n){out.fill(Infinity);return out;}
  const nR=rects.n, lim=maxDist>0?maxDist:Infinity;
  // sort rect ids by center x; each leaf scans only the x-window its own box + lim can reach
  const cx=new Float64Array(nR);
  for(let q=0;q<nR;q++){
    const a=rects.ax[q];
    cx[q]=a===0?rects.p[q]:(rects.b1[q]===0?(rects.lo1[q]+rects.hi1[q])*0.5:(rects.lo2[q]+rects.hi2[q])*0.5);}
  const ord=new Int32Array(nR);
  for(let q=0;q<nR;q++)ord[q]=q;
  const oa=Array.prototype.slice.call(ord).sort((a,b)=>cx[a]-cx[b]);
  for(let q=0;q<nR;q++)ord[q]=oa[q];
  const sx=new Float64Array(nR);
  for(let q=0;q<nR;q++)sx[q]=cx[ord[q]];
  const lower=x=>{let lo=0,hi=nR;while(lo<hi){const mid=(lo+hi)>>1;if(sx[mid]<x)lo=mid+1;else hi=mid;}return lo;};
  const halfSpan=rects.maxHalfSpan!=null?rects.maxHalfSpan:_maxHalfSpan(rects);
  for(let l=0;l<nL;l++){
    const b=lb[l];
    let best=Infinity;
    const from=lower(b[0]-lim-halfSpan), to=lower(b[3]+lim+halfSpan);
    for(let t=from;t<to;t++){
      const q=ord[t];
      const a=rects.ax[q], u=rects.b1[q], v=rects.b2[q];
      const da=Math.max(0,b[a]-rects.p[q],rects.p[q]-b[a+3]);
      if(da>=best)continue;
      const d1=Math.max(0,b[u]-rects.hi1[q],rects.lo1[q]-b[u+3]);
      const d2=Math.max(0,b[v]-rects.hi2[q],rects.lo2[q]-b[v+3]);
      const d=Math.hypot(da,d1,d2);
      if(d<best){best=d;if(best<=0)break;}}
    out[l]=best;}
  return out;}
function _maxHalfSpan(rects){
  let m=0;
  for(let q=0;q<rects.n;q++){
    const s=Math.max(rects.hi1[q]-rects.lo1[q],rects.hi2[q]-rects.lo2[q])*0.5;
    if(s>m)m=s;}
  return m;}

export function buildDofMap(grid){
  if(!grid)return null;
  return derive(grid,"dofmap",[grid.leafCorner||null,grid.prolong||null,grid.slotPos||null],()=>buildDofMapOf(grid));}
function buildDofMapOf(grid){
  const t0=_now();
  const {root,fineW,latticeDepth,rootConsistent}=gridRoot(grid);
  const sp=grid.slotPos||[];
  const n=Math.max(grid.numSlots|0,sp.length|0);

  // ---- true positions, flattened once (identity is the contract: everything downstream reads this) ----
  const pos=new Float64Array(3*n);
  for(let s=0;s<n;s++){const p=sp[s];if(!p)continue;pos[3*s]=p[0];pos[3*s+1]=p[1];pos[3*s+2]=p[2];}

  const leafCorner=grid.leafCorner||[], leafBox=grid.leafBox||[], leafI=grid.leafI||[],
        leafDepth=grid.leafDepth||[], nL=leafCorner.length;

  const N1=Math.pow(2,latticeDepth)+1;                     // coords run 0..2^latticeDepth inclusive
  const key=new Float64Array(n).fill(-1);
  let keyConflicts=0;
  for(let l=0;l<nL;l++){
    const oct=leafCorner[l], I=leafI[l];
    if(!oct||!I)continue;
    const shift=latticeDepth-(leafDepth[l]|0);
    if(shift<0){keyConflicts++;continue;}
    const step=Math.pow(2,shift);
    for(let c=0;c<8;c++){
      const s=oct[c];
      if(s<0||s>=n)continue;
      const X=(I[0]+((c&4)?1:0))*step, Y=(I[1]+((c&2)?1:0))*step, Z=(I[2]+((c&1)?1:0))*step;
      const k=(X*N1+Y)*N1+Z;
      if(key[s]<0)key[s]=k; else if(key[s]!==k)keyConflicts++;}}

  // ---- owning-leaf centroid per slot (for the render displacement), accumulated in one pass ----
  const cen=new Float64Array(3*n), owners=new Int32Array(n);
  for(let l=0;l<nL;l++){
    const oct=leafCorner[l], b=leafBox[l];
    if(!oct||!b)continue;
    const mx=(b[0]+b[3])*0.5, my=(b[1]+b[4])*0.5, mz=(b[2]+b[5])*0.5;
    for(let c=0;c<8;c++){const s=oct[c];if(s<0||s>=n)continue;
      cen[3*s]+=mx;cen[3*s+1]+=my;cen[3*s+2]+=mz;owners[s]++;}}

  const rows=(grid.prolong&&grid.prolong.rows)||[];
  const masterOf=new Int32Array(n).fill(-1);
  const clsOf=new Array(n);
  for(let s=0;s<n;s++){
    const row=s<rows.length?rows[s]:null;
    if(!row||row.length===0){clsOf[s]="u"+s;continue;}          // unconstrained: its own class
    if(row.length===1){masterOf[s]=row[0][0]|0;clsOf[s]=row[0][0]|0;continue;}
    let sig="h";
    const ms=[];
    for(let k=0;k<row.length;k++)if(Math.abs(row[k][1])>1e-9)ms.push(row[k][0]|0);
    ms.sort((a,b)=>a-b);
    for(let k=0;k<ms.length;k++)sig+=":"+ms[k];
    clsOf[s]=sig;}

  // ---- corner groups: slots sharing a lattice corner, then split families inside them ----
  const idx=new Int32Array(n);
  for(let s=0;s<n;s++)idx[s]=s;
  const order=Array.prototype.slice.call(idx).sort((a,b)=>key[a]-key[b]||a-b);
  const groupOf=new Int32Array(n).fill(-1);
  const groupSlots=new Int32Array(n);
  const groupPtrA=[0];
  const isSplit=new Uint8Array(n);
  const famPtrA=[0], famSlotsA=[];
  let gWrite=0, nGroups=0, splitSlots=0;
  for(let i=0;i<order.length;){
    const k=key[order[i]];
    let j=i;
    while(j<order.length&&key[order[j]]===k)j++;
    if(k<0){i=j;continue;}                                      // slots no leaf corner references
    const start=gWrite;
    for(let t=i;t<j;t++){groupSlots[gWrite++]=order[t];groupOf[order[t]]=nGroups;}
    groupPtrA.push(gWrite);
    // distinct coupling classes at this corner -> a decoupled family (one representative per class)
    const seen=new Map();
    for(let t=start;t<gWrite;t++){const s=groupSlots[t];if(!seen.has(clsOf[s]))seen.set(clsOf[s],s);}
    if(seen.size>1){
      for(let t=start;t<gWrite;t++){isSplit[groupSlots[t]]=1;splitSlots++;}
      for(const s of seen.values())famSlotsA.push(s);
      famPtrA.push(famSlotsA.length);}
    nGroups++;
    i=j;}
  const groupPtr=Int32Array.from(groupPtrA);
  const famPtr=Int32Array.from(famPtrA), famSlots=Int32Array.from(famSlotsA);

  const render=new Float64Array(pos);
  const push=0.22*fineW;
  for(let s=0;s<n;s++){
    if(!isSplit[s]||!owners[s])continue;
    const cxs=cen[3*s]/owners[s]-pos[3*s], cys=cen[3*s+1]/owners[s]-pos[3*s+1], czs=cen[3*s+2]/owners[s]-pos[3*s+2];
    const L=Math.hypot(cxs,cys,czs);
    if(!(L>0))continue;
    render[3*s]=pos[3*s]+cxs/L*push;render[3*s+1]=pos[3*s+1]+cys/L*push;render[3*s+2]=pos[3*s+2]+czs/L*push;}

  const graph=buildGraph(grid,pos,fineW,n);

  const map={n,grid,root,fineW,latticeDepth,rootConsistent,pos,render,graph,masterOf,
    groupOf,groupPtr,groupSlots,isSplit,famPtr,famSlots,
    stats:{slots:n,leaves:nL,masters:grid.numMasters|0,edges:graph.undirected,
           groups:nGroups,splitFamilies:famPtr.length-1,splitSlots,keyConflicts,
           buildMs:_now()-t0}};
  return map;}

function buildGraph(grid,pos,fineW,nSlots){
  const leafCorner=grid.leafCorner||[], nL=leafCorner.length;
  const rows=(grid.prolong&&grid.prolong.rows)||[];
  const m2s=grid.masterToSlot||[];
  const n=nSlots;
  let cap=nL*12;
  for(let s=0;s<rows.length;s++)cap+=rows[s]?rows[s].length:0;
  const pa=new Int32Array(cap), pb=new Int32Array(cap);
  let np=0;
  const BITS=[4,2,1];
  for(let l=0;l<nL;l++){
    const oct=leafCorner[l];
    if(!oct)continue;
    for(let c=0;c<8;c++){
      const a=oct[c];
      if(a<0||a>=n)continue;
      for(let q=0;q<3;q++){
        const bit=BITS[q];
        if(c&bit)continue;
        const b=oct[c|bit];
        if(b<0||b>=n||b===a)continue;
        pa[np]=a;pb[np]=b;np++;}}}
  const prolongFrom=np;
  for(let s=0;s<rows.length&&s<n;s++){
    const row=rows[s];
    if(!row)continue;
    for(let k=0;k<row.length;k++){
      const e=row[k];
      if(!e||!(Math.abs(e[1])>1e-9))continue;
      const t=m2s[e[0]];
      if(t==null||t<0||t>=n||t===s)continue;
      pa[np]=s;pb[np]=t;np++;}}

  // ---- CSR fill (both directions), then per-row sort + dedupe ----
  const deg=new Int32Array(n);
  for(let i=0;i<np;i++){deg[pa[i]]++;deg[pb[i]]++;}
  const rp=new Int32Array(n+1);
  for(let s=0;s<n;s++)rp[s+1]=rp[s]+deg[s];
  const fill=new Int32Array(n);
  const eb=new Int32Array(rp[n]), wb=new Float64Array(rp[n]);
  const wmin=fineW*0.01;
  for(let i=0;i<np;i++){
    const a=pa[i], b=pb[i];
    // floor, not ||: a NEAR-coincident pair must not make a route look free either
    const w=Math.max(Math.hypot(pos[3*a]-pos[3*b],pos[3*a+1]-pos[3*b+1],pos[3*a+2]-pos[3*b+2]),wmin);
    let o=rp[a]+fill[a]++;eb[o]=b;wb[o]=w;
    o=rp[b]+fill[b]++;eb[o]=a;wb[o]=w;}
  // rows are short (a slot touches a handful of leaves), so an insertion sort beats a comparator sort
  const newDeg=new Int32Array(n);
  for(let s=0;s<n;s++){
    const from=rp[s], to=rp[s+1];
    for(let i=from+1;i<to;i++){
      const v=eb[i], w=wb[i];
      let j=i-1;
      while(j>=from&&eb[j]>v){eb[j+1]=eb[j];wb[j+1]=wb[j];j--;}
      eb[j+1]=v;wb[j+1]=w;}
    let out=from;
    for(let i=from;i<to;i++){
      if(i>from&&eb[i]===eb[out-1]){if(wb[i]<wb[out-1])wb[out-1]=wb[i];continue;}
      eb[out]=eb[i];wb[out]=wb[i];out++;}
    newDeg[s]=out-from;}
  const rowptr=new Int32Array(n+1);
  for(let s=0;s<n;s++)rowptr[s+1]=rowptr[s]+newDeg[s];
  const edges=new Int32Array(rowptr[n]), w=new Float64Array(rowptr[n]);
  for(let s=0;s<n;s++){
    const from=rp[s], o=rowptr[s];
    for(let i=0;i<newDeg[s];i++){edges[o+i]=eb[from+i];w[o+i]=wb[from+i];}}
  return {n,rowptr,edges,w,undirected:rowptr[n]/2,boxPairs:prolongFrom,prolongPairs:np-prolongFrom};}

// Search scratch per graph (visit stamps, heap), reused across calls so the all-routes run does not refill n-length arrays per pair
const scratches=new WeakMap();
function scratchOf(g){
  let s=scratches.get(g);
  if(!s||s.dist.length!==g.n){
    s={dist:new Float64Array(g.n),prev:new Int32Array(g.n),stamp:new Int32Array(g.n),run:0,hn:new Int32Array(1024),hd:new Float64Array(1024)};
    scratches.set(g,s);}
  return s;}
function heapGrow(s,need){
  if(s.hn.length>=need)return;
  let cap=s.hn.length;
  while(cap<need)cap*=2;
  const hn=new Int32Array(cap), hd=new Float64Array(cap);
  hn.set(s.hn);hd.set(s.hd);s.hn=hn;s.hd=hd;}

export function dijkstraCSR(g,a,b){
  if(!g||a<0||b<0||a>=g.n||b>=g.n)return null;
  const S=scratchOf(g);
  const run=++S.run, dist=S.dist, prev=S.prev, stamp=S.stamp;
  const rowptr=g.rowptr, edges=g.edges, w=g.w;
  let hn=S.hn, hd=S.hd, hs=0;
  const push=(v,d)=>{
    heapGrow(S,hs+1);hn=S.hn;hd=S.hd;
    let i=hs++;hn[i]=v;hd[i]=d;
    while(i>0){const p=(i-1)>>1;if(hd[p]<=hd[i])break;
      const tv=hn[p];hn[p]=hn[i];hn[i]=tv;const td=hd[p];hd[p]=hd[i];hd[i]=td;i=p;}};
  stamp[a]=run;dist[a]=0;prev[a]=-1;
  push(a,0);
  let found=a===b;
  while(hs){
    const u=hn[0], du=hd[0];
    hs--;
    if(hs){hn[0]=hn[hs];hd[0]=hd[hs];
      let i=0;
      for(;;){let m=i;const l=2*i+1,r=2*i+2;
        if(l<hs&&hd[l]<hd[m])m=l;
        if(r<hs&&hd[r]<hd[m])m=r;
        if(m===i)break;
        const tv=hn[m];hn[m]=hn[i];hn[i]=tv;const td=hd[m];hd[m]=hd[i];hd[i]=td;i=m;}}
    if(u===b){found=true;break;}
    if(du>dist[u])continue;
    for(let k=rowptr[u];k<rowptr[u+1];k++){
      const v=edges[k], nd=du+w[k];
      if(stamp[v]!==run||nd<dist[v]){stamp[v]=run;dist[v]=nd;prev[v]=u;push(v,nd);}}}
  if(!found||stamp[b]!==run)return null;
  let len=0;
  for(let v=b;v!==a;v=prev[v])len++;
  const path=new Int32Array(len+1);
  let v=b;
  for(let i=len;i>=0;i--){path[i]=v;v=prev[v];}
  return {path,length:dist[b]};}

export function bfsFlood(g,src,maxDepth){
  if(!g||src<0||src>=g.n)return {ea:new Int32Array(0),eb:new Int32Array(0),depth:new Int32Array(0),reached:0};
  const S=scratchOf(g);
  const run=++S.run, stamp=S.stamp, dist=S.dist;
  const rowptr=g.rowptr, edges=g.edges;
  const ea=[], ebl=[], dep=[];
  stamp[src]=run;dist[src]=0;
  let frontier=[src];
  for(let d=1;d<=maxDepth&&frontier.length;d++){
    const next=[];
    for(let i=0;i<frontier.length;i++){
      const u=frontier[i];
      for(let k=rowptr[u];k<rowptr[u+1];k++){
        const v=edges[k];
        if(stamp[v]===run)continue;
        stamp[v]=run;dist[v]=d;next.push(v);ea.push(u);ebl.push(v);dep.push(d);}}
    frontier=next;}
  return {ea:Int32Array.from(ea),eb:Int32Array.from(ebl),depth:Int32Array.from(dep),reached:ea.length};}

export function routeAll(g,pairA,pairB,onProgress){
  const N=pairA.length;
  const lengths=new Float64Array(N);
  const ptr=new Int32Array(N+1);
  const chunks=new Array(N);
  let severed=0, total=0, last=_now();
  for(let i=0;i<N;i++){
    const r=dijkstraCSR(g,pairA[i],pairB[i]);
    if(!r){lengths[i]=NaN;chunks[i]=null;severed++;}
    else{lengths[i]=r.length;chunks[i]=r.path;total+=r.path.length;}
    ptr[i+1]=total;
    if(onProgress){const t=_now();if(t-last>60||i===N-1){last=t;onProgress(i+1,N);}}}
  const nodes=new Int32Array(total);
  for(let i=0;i<N;i++)if(chunks[i])nodes.set(chunks[i],ptr[i]);
  return {lengths,pathPtr:ptr,pathNodes:nodes,severed};}

function _now(){return (typeof performance!=="undefined"&&performance.now)?performance.now():Date.now();}

export default {gridRoot,cutRects,cutQuads,leafCutDist,buildDofMap,buildGraph,dijkstraCSR,bfsFlood,routeAll};
