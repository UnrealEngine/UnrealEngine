"use strict";
import {jobLanes, laneIndexOf} from "../model/lanes.js";
import {focusedLane, focusLaneIndex, setFocusLane} from "../model/session.js";
import {fitCanvas} from "../core/math.js";
import {UI} from "./colorsrc.js";

// Merged job timeline: one row per concurrently-running chart (Y = lane), X = wall-clock seconds since
// the capture started. Only shown when a solve has more than one job lane; a lone main solve keeps the
// old single-timeline chrome untouched.
const $=s=>document.querySelector(s);
const ROW=14, PAD_L=170, PAD_R=14, PAD_T=6, MAX_ROWS=14, MAX_FRAME_TICKS=600;

export function createLanesStrip(ctx){
  const {store,session,shell}=ctx;
  const box=$("#lanes"), lc=$("#lc"), lctx=lc&&lc.getContext("2d");

  function lanesVisible(){return jobLanes(store).length>1;}

  // The strip's height follows the lane count up to MAX_ROWS; past that the canvas grows and the strip scrolls
  function syncLanesChrome(){
    if(!box)return;
    const n=jobLanes(store).length;
    const h=PAD_T*2+ROW*Math.min(MAX_ROWS,n);if(box.style.height!==h+"px")box.style.height=h+"px";
    const ch=PAD_T*2+ROW*n;if(lc&&lc.style.height!==ch+"px")lc.style.height=ch+"px";
  }

  function timeSpan(){let t1=store.tsMax||0;for(const l of jobLanes(store)){if(l.tsEnd!=null&&l.tsEnd>t1)t1=l.tsEnd;}return Math.max(t1,1e-3);}
  function chartOf(L){return (L.chart>=0&&store.charts.find(c=>c.i===L.chart))||null;}
  function laneSteps(li){const out=[];store.steps.forEach((st,si)=>{if(st&&laneIndexOf(store,st.scope)===li)out.push([si,st]);});return out;}
  function laneScopes(li){const out=[];
    for(const id in store.scopes){const n=+id;if(store.lanes[li]&&n!==store.lanes[li].scope&&laneIndexOf(store,n)===li)out.push(store.scopes[id]);}
    return out;}

  function drawLanes(){
    if(!lctx||!lanesVisible()||box.style.display==="none")return;
    const lanes=jobLanes(store);
    const f=fitCanvas(lc);lctx.setTransform(f.dpr,0,0,f.dpr,0,0);lctx.clearRect(0,0,f.w,f.h);
    const W=f.w,T1=timeSpan(),X=t=>PAD_L+(W-PAD_L-PAD_R)*(Math.max(0,Math.min(T1,t))/T1);
    const focus=focusedLane(store,session);
    lctx.font="10px "+UI.mono;lctx.textBaseline="middle";
    lanes.forEach((L,row)=>{
      const li=store.lanes.indexOf(L),y=PAD_T+row*ROW,cy=y+ROW/2,x0=X(L.ts||0),x1=X(L.tsEnd!=null?L.tsEnd:T1);
      // band
      lctx.fillStyle=L===focus?"rgba(58,166,255,.16)":"rgba(255,255,255,.05)";
      lctx.fillRect(x0,y+2,Math.max(1,x1-x0),ROW-4);
      // frame ticks
      const FR=L.frames,stride=Math.max(1,Math.ceil(FR.length/MAX_FRAME_TICKS));
      lctx.fillStyle="rgba(201,211,222,.22)";
      for(let i=0;i<FR.length;i+=stride){const fr=FR[i];if(fr.ts==null)continue;lctx.fillRect(X(fr.ts),y+4,1,ROW-8);}
      // steps: accepted / rejected / scoring
      for(const [,st] of laneSteps(li)){if(st.ts==null)continue;const sx=X(st.ts),ex=X(st.tsDone!=null?st.tsDone:T1);
        const v=st.verdict;lctx.fillStyle=v?(v.accepted?"rgba(70,211,154,.55)":"rgba(255,90,60,.45)"):"rgba(255,207,74,.35)";
        lctx.fillRect(sx,y+3,Math.max(2,ex-sx),ROW-6);}
      // nested scopes (islands, sever subs) as a thin line under the band
      lctx.fillStyle="rgba(58,166,255,.7)";
      for(const sc of laneScopes(li)){if(sc.ts==null)continue;lctx.fillRect(X(sc.ts),y+ROW-3,Math.max(2,X(sc.tsEnd!=null?sc.tsEnd:T1)-X(sc.ts)),1.5);}
      // focus outline
      if(L===focus){lctx.strokeStyle=UI.cool;lctx.lineWidth=1;lctx.strokeRect(x0+.5,y+1.5,Math.max(1,x1-x0)-1,ROW-3);}
      // label
      const ch=chartOf(L);
      lctx.fillStyle=L===focus?UI.text:UI.muted;
      lctx.fillText(L.label+(ch?`  ${ch.V}v ${ch.F}f`:""),8,cy,PAD_L-14);
    });
    // time cursor: the focused lane's frame on screen
    const fr=focus.frames[session.playheads[focus.scope]||0];   // the focused lane's playhead is the session's
    if(fr&&fr.ts!=null){const x=X(fr.ts);lctx.strokeStyle=UI.warn;lctx.lineWidth=1.2;lctx.beginPath();lctx.moveTo(x,2);lctx.lineTo(x,f.h-2);lctx.stroke();}
    // axis ticks, pinned to the visible bottom of the strip when it scrolls
    const yAxis=Math.min(f.h,box.scrollTop+box.clientHeight);
    lctx.fillStyle=UI.dim;lctx.font="9px "+UI.mono;
    const nT=5;for(let i=0;i<=nT;i++){const t=T1*i/nT,x=X(t);lctx.fillRect(x,yAxis-3,1,3);if(i<nT)lctx.fillText(t.toFixed(1)+"s",x+2,yAxis-8);}
  }

  function laneAt(clientY){
    const r=lc.getBoundingClientRect(),row=Math.floor((clientY-r.top-PAD_T)/ROW),lanes=jobLanes(store);
    return row>=0&&row<lanes.length?store.lanes.indexOf(lanes[row]):-1;
  }
  function scrubTime(clientX){
    const r=lc.getBoundingClientRect(),t=(clientX-r.left-PAD_L)/(r.width-PAD_L-PAD_R)*timeSpan();
    const L=focusedLane(store,session),FR=L.frames;if(!FR.length)return;
    let p=0;for(let i=0;i<FR.length;i++){if(FR[i].ts!=null&&FR[i].ts<=t)p=i;}
    session.playheads[L.scope]=p;session.playing=false;session.inspect=null;shell.schedule();
  }
  let scrubbing=false;
  if(lc){
    lc.addEventListener("pointerdown",e=>{const li=laneAt(e.clientY);box.focus({preventScroll:true});
      if(li>=0&&li!==focusLaneIndex(store,session)){setFocusLane(store,session,li);shell.notifyChange(true);}
      scrubbing=true;lc.setPointerCapture(e.pointerId);scrubTime(e.clientX);});
    lc.addEventListener("pointermove",e=>{if(scrubbing)scrubTime(e.clientX);});
    addEventListener("pointerup",()=>scrubbing=false);
    box.addEventListener("scroll",drawLanes);
    // Once clicked, up/down step the focused lane in row order
    box.tabIndex=0;
    box.addEventListener("keydown",e=>{
      if(e.key!=="ArrowUp"&&e.key!=="ArrowDown")return;
      e.preventDefault();e.stopPropagation();
      const lanes=jobLanes(store),row=lanes.indexOf(focusedLane(store,session));
      const next=Math.max(0,Math.min(lanes.length-1,row+(e.key==="ArrowDown"?1:-1)));
      if(next===row)return;
      setFocusLane(store,session,store.lanes.indexOf(lanes[next]));
      const y=PAD_T+next*ROW;
      if(y<box.scrollTop)box.scrollTop=y;
      else if(y+ROW>box.scrollTop+box.clientHeight)box.scrollTop=y+ROW-box.clientHeight;
      shell.notifyChange(true);});
  }
  return {lanesVisible,syncLanesChrome,drawLanes};
}
