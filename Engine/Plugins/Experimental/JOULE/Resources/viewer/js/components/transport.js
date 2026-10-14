"use strict";
import {fmt} from "../core/format.js";
import {curFrames} from "../model/session.js";
import {fitCanvas} from "../core/math.js";
import {UI} from "./colorsrc.js";

const $=s=>document.querySelector(s);


// Boundary frame indices, same rule the bars are drawn from -- so shift-scrub lands exactly on a bar.
function frameBoundaries(FR){
  const b=[0];
  for(let i=1;i<FR.length;i++){ if(FR[i].topo!==FR[i-1].topo||FR[i].track!==FR[i-1].track||(FR[i].round!=null&&FR[i].round!==FR[i-1].round)) b.push(i); }
  return b;
}

// The playhead's chrome over one page's store/session: the energy ribbon, scrubbing, the buttons, playback and the readout
export function createTransport(ctx){
  const {store,session,shell}=ctx;
  const ec=$("#ec"), ectx=ec&&ec.getContext("2d");
  const frames=()=>curFrames(store,session);
  const inCand=()=>!!(session.inspect&&session.inspect.cand!=null);

  function syncPlayBtn(){const b=$("#play");if(b)b.textContent=session.playing?"⏸":"▶";}
  // a shortened track (a candidate's probe iters) can leave the playhead past the end
  function clampPlayhead(){const n=frames().length;if(session.playhead>=n)session.playhead=Math.max(0,n-1);}

  // ---------- energy ribbon ----------
  function drawEnergy(){
    if(!ec)return;
    const f=fitCanvas(ec);ectx.setTransform(f.dpr,0,0,f.dpr,0,0);ectx.clearRect(0,0,f.w,f.h);
    const candMode=inCand();
    const lbl=$("#ribbon .lbl");
    if(lbl)lbl.textContent=candMode
      ?`candidate ${session.inspect.cand} · probe convergence (JOULE · iteration)`
      :"JOULE distortion · global iteration";
    const FR=frames();const n=FR.length;if(!n)return;
    let mn=1e30,mx=-1e30;for(const fr of FR){const v=fr.joule;if(Number.isFinite(v)){if(v<mn)mn=v;if(v>mx)mx=v;}}
    if(mx<=mn)mx=mn+1;const pad=14,W=f.w,H=f.h;
    const X=i=>pad+(W-2*pad)*(n<2?0:i/(n-1)), Y=v=>H-22-(H-34)*((v-mn)/(mx-mn));
    if(!candMode){   // boundaries: mesh changes (solid), phase changes (dashed), round changes (dotted), subdivisions (gold dash) and field-live (green dash), main timeline only
      let lastLabelX=-1e9;
      ectx.lineWidth=1;
      FR.forEach((fr,i)=>{
        if(!i)return;
        const meshChanged=fr.topo!==FR[i-1].topo, phaseChanged=fr.track!==FR[i-1].track;
        const roundChanged=fr.round!=null&&fr.round!==FR[i-1].round, subdivided=roundChanged&&!!fr.refined;
        const liveChanged=!!fr.live&&!FR[i-1].live;
        if(!meshChanged&&!phaseChanged&&!roundChanged&&!liveChanged)return;
        const x=X(i);
        ectx.strokeStyle=meshChanged?"rgba(255,90,60,.55)":subdivided?"rgba(255,210,60,.7)":liveChanged?"rgba(110,220,160,.65)":phaseChanged?"rgba(150,170,200,.35)":"rgba(120,190,255,.3)";
        ectx.setLineDash(meshChanged?[]:subdivided?[2,2]:liveChanged?[5,2]:phaseChanged?[3,3]:[1,3]);
        ectx.beginPath();ectx.moveTo(x,14);ectx.lineTo(x,H-22);ectx.stroke();
        ectx.setLineDash([]);
        if(phaseChanged&&x-lastLabelX>42){          // labels only on phase changes, and only when they fit
          ectx.save();ectx.fillStyle=UI.muted;ectx.font="9px "+UI.mono;
          ectx.translate(x+2,16);ectx.fillText(fr.track,0,0);ectx.restore();
          lastLabelX=x;
        }
      });}
    ectx.strokeStyle=candMode?UI.warn:UI.cool;ectx.lineWidth=1.6;ectx.beginPath();
    let pen=false;   // diverged (null-energy) frames leave a gap instead of a bogus point at Y(0)
    FR.forEach((fr,i)=>{if(!Number.isFinite(fr.joule)){pen=false;return;}
      const x=X(i),y=Y(fr.joule);pen?ectx.lineTo(x,y):ectx.moveTo(x,y);pen=true;});ectx.stroke();
    // playhead
    const px=X(session.playhead);ectx.strokeStyle=UI.warn;ectx.lineWidth=1.5;
    ectx.beginPath();ectx.moveTo(px,10);ectx.lineTo(px,H-18);ectx.stroke();
    ectx.fillStyle=UI.warn;ectx.fillRect(px-3,8,6,4);
    ectx.fillStyle=UI.muted;ectx.font="10px "+UI.mono;
    ectx.fillText(mx.toFixed(4),W-pad-46,20);ectx.fillText(mn.toFixed(4),W-pad-46,H-24);
  }

  function scrubAt(clientX,bSnap){
    if(!ec)return;
    const r=ec.getBoundingClientRect(),FR=frames(),n=FR.length;if(!n)return;
    const t=(clientX-r.left-14)/(r.width-28);let p=Math.max(0,Math.min(n-1,Math.round(t*(n-1))));
    if(bSnap&&!inCand()){                       // shift: snap to the nearest mesh/phase boundary
      const B=frameBoundaries(FR);
      let best=p,bd=1e9;
      for(const i of B){const d=Math.abs(i-p);if(d<bd){bd=d;best=i;}}
      p=best;
    }
    session.playhead=p;session.playing=false;syncPlayBtn();shell.schedule();}

  let scrubbing=false;
  if(ec){
    ec.addEventListener("pointerdown",e=>{scrubbing=true;ec.setPointerCapture(e.pointerId);scrubAt(e.clientX,e.shiftKey);});
    ec.addEventListener("pointermove",e=>{if(scrubbing)scrubAt(e.clientX,e.shiftKey);});
    addEventListener("pointerup",()=>scrubbing=false);
  }

  // ---------- transport buttons + playback ----------
  function toFrame(p){session.playhead=p;session.playing=false;syncPlayBtn();shell.schedule();}
  const btn=(id,fn)=>{const b=$(id);if(b)b.onclick=fn;};
  btn("#first",()=>toFrame(0));
  btn("#last",()=>toFrame(Math.max(0,frames().length-1)));
  btn("#prev",()=>toFrame(Math.max(0,session.playhead-1)));
  btn("#next",()=>toFrame(Math.min(frames().length-1,session.playhead+1)));
  btn("#speed",()=>{session.speed=session.speed===1?2:session.speed===2?4:1;$("#speed").textContent=session.speed+"×";});
  let acc=0,lastT=0;
  btn("#play",()=>{session.playing=!session.playing;
    if(session.playing){const FR=frames();if(session.playhead>=FR.length-1)session.playhead=0;   // restart from 0 if at the end
      acc=0;lastT=0;requestAnimationFrame(loop);}                                            // RAF -> first loop() gets a real t
    syncPlayBtn();});
  function loop(t){if(!session.playing)return;if(!lastT)lastT=t;acc+=(t-lastT)/1000;lastT=t;
    const FR=frames();const stride=Math.floor(acc*session.speed*30);if(stride>=1){session.playhead+=stride;acc=0;
      if(session.playhead>=FR.length-1){session.playhead=FR.length-1;session.playing=false;syncPlayBtn();}shell.schedule();}
    if(session.playing)requestAnimationFrame(loop);else lastT=0;}
  function click(id){const b=$(id);if(b&&b.onclick)b.onclick();}

  function onKey(e){
    switch(e.key){
      case " ": e.preventDefault(); click("#play"); return true;
      case "ArrowLeft": click("#prev"); return true;
      case "ArrowRight": click("#next"); return true;
      case "Home": click("#first"); return true;
      case "End": click("#last"); return true;
    }
    return false;
  }

  // ---------- frame readout ----------
  function renderReadout(){
    const FR=frames(),fr=FR[session.playhead];
    const put=(id,v)=>{const el=$(id);if(el)el.textContent=v;};
    put("#fidx",`${FR.length?session.playhead+1:0}/${FR.length}`);
    put("#ftrack",fr?(fr.track+(fr.cand>=0?" #"+fr.cand:(fr.step>=0?" "+(fr.step+1):""))):"—");
    put("#fjoule",fr?fmt(fr.joule):"—");
    put("#fsd",fr?(+fr.sd).toFixed(3):"—");
    put("#fg",fr?(+fr.g).toExponential(2):"—");
  }

  return {syncPlayBtn,clampPlayhead,drawEnergy,scrubAt,onKey,renderReadout};
}
