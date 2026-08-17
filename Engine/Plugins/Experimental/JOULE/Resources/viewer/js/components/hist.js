"use strict";
import {turbo} from "../core/ramps.js";

const $=s=>document.querySelector(s);
export const histMax={};   // metric -> {x,y}, grow-only

export function resetHistMax(){for(const k in histMax)delete histMax[k];}

// cvId/lblId are element ids (no '#'); D = {vals:[...], metric:"name", max:number} or null.
export function drawSpectrum(cvId,lblId,D){
  const cv=$("#"+cvId); if(!cv)return;
  const box=cv.parentElement, W=Math.max(80,box?box.clientWidth:200), H=132, dpr=devicePixelRatio||1;
  cv.width=(W*dpr)|0; cv.height=(H*dpr)|0; cv.style.height=H+"px";
  const g=cv.getContext("2d"); g.setTransform(dpr,0,0,dpr,0,0); g.clearRect(0,0,W,H);
  const lbl=$("#"+lblId);
  if(!D||!D.vals||!D.vals.length){ g.fillStyle="#6b7886";g.font="11px monospace";g.fillText("no samples",8,20);
    if(lbl)lbl.textContent=""; return; }
  const vals=D.vals, n=vals.length;
  const hm=histMax[D.metric]||(histMax[D.metric]={x:1e-9,y:1});
  const mx=hm.x=Math.max(hm.x, D.max>1e-9?D.max:1e-9);           // session X max (grows only) -> stable X axis
  const NB=56, bins=new Array(NB).fill(0);
  for(let i=0;i<n;i++){let b=(vals[i]/mx*NB)|0; if(b<0)b=0; if(b>=NB)b=NB-1; bins[b]++;}
  let cmax=1; for(let b=0;b<NB;b++)if(bins[b]>cmax)cmax=bins[b];
  const ymax=hm.y=Math.max(hm.y, cmax);                          // session Y max (grows only) -> stable bar heights
  const padL=4,padR=4,padT=6,padB=13,plotW=W-padL-padR,plotH=H-padT-padB,bw=plotW/NB;
  for(let b=0;b<NB;b++){const h=plotH*bins[b]/ymax,x=padL+b*bw,y=padT+plotH-h;   // turbo-colored bars = spectral
    g.fillStyle=turbo(b/(NB-1)); g.fillRect(x,y,Math.max(0.8,bw-0.4),h);}
  const sorted=Array.prototype.slice.call(vals).sort((a,b)=>a-b), pct=q=>sorted[Math.min(n-1,(q*n)|0)];
  [[.5,"#eef2f7","p50"],[.9,"#e0a63c","p90"],[.99,"#d1495b","p99"]].forEach(([q,cl,nm])=>{
    const xv=padL+plotW*Math.min(1,pct(q)/mx);
    g.strokeStyle=cl;g.lineWidth=1;g.beginPath();g.moveTo(xv,padT);g.lineTo(xv,padT+plotH);g.stroke();
    g.fillStyle=cl;g.font="9px monospace";g.fillText(nm,Math.min(W-20,xv+2),padT+8);});
  g.fillStyle="#7d8794";g.font="10px monospace";g.fillText("0",padL,H-2);g.fillText(mx.toFixed(3),W-padR-42,H-2);
  if(lbl)lbl.innerHTML=`<b style="color:#c9d3de">${D.metric}</b> · n ${n} · Xmax ${mx.toFixed(3)} · p50 ${pct(.5).toFixed(3)} · p90 ${pct(.9).toFixed(3)} · p99 ${pct(.99).toFixed(3)}`;
}
