"use strict";
// SplitPanes: the left 3D / right UV layout the back-transfer and projection modes share. Per-pane pan/zoom views,
// the orbit camera for the left pane, which pane a client x lands in, cursor-anchored wheel zoom, the per-pane zoom
// buttons and the double-click reset. `paneLocal` keeps the right pane's view in pane px (its GL viewport starts at
// the pane, so the shader pans in that frame); otherwise views are canvas px (the 2d pane clips and translates).
import {makeCamera, makeView} from "../core/math.js";

const ZOOM_MIN=0.2, ZOOM_MAX=60;   // the fine mesh is dense: a deeper zoom than the solve view's 40
const ZOOM_STEP=1.3;               // one pad click = +-30 %, about two wheel notches

export function createSplitPanes(opts){
  const o=opts||{};
  const cam=makeCamera(o.pitch==null?0.5:o.pitch,o.yaw==null?0.6:o.yaw);
  const paneLocal=!!o.paneLocal;
  let views=[makeView(),makeView()];      // [0]=3D left, [1]=UV right
  let drag=null;                          // {pi,x,y,x0,y0,rot}
  let active=false;                       // this split owns #zoomL/#zoomR only while its mode is on screen

  const paneOf=(mesh,cx)=>{const r=mesh.getBoundingClientRect();return (cx-r.left)<r.width/2?0:1;};
  const paneX0=(pi,r)=>(paneLocal&&pi)?r.width/2:0;   // where this pane's x origin sits on the canvas
  function resetViews(){views=[makeView(),makeView()];}
  function resetView(pi){views[pi]=makeView();}   // pan/zoom only; the camera keeps its orbit
  function resetPane(pi){resetView(pi); if(pi===0){cam.rot[0]=o.pitch==null?0.5:o.pitch;cam.rot[1]=o.yaw==null?0.6:o.yaw;}}
  // zoom about the pane's centre
  function zoomPane(mesh,pi,dir){
    const r=mesh.getBoundingClientRect(),my=r.height*0.5,mx=(pi===0?r.width*0.25:r.width*0.75)-paneX0(pi,r),v=views[pi];
    const nk=Math.max(ZOOM_MIN,Math.min(ZOOM_MAX,v.k*(dir>0?ZOOM_STEP:1/ZOOM_STEP))),ef=nk/v.k;
    v.x=mx-ef*(mx-v.x); v.y=my-ef*(my-v.y); v.k=nk;}
  // left pane: drag rotates (shift pans); right pane: drag pans. Returns true when something moved.
  function onPointer(type,e,v){
    if(type==="down"){const pi=paneOf(v.mesh,e.clientX);
      drag={pi,x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,rot:(pi===0&&!e.shiftKey)};
      try{v.mesh.setPointerCapture(e.pointerId);}catch(_){} return false;}
    if(type==="move"){if(!drag)return false;
      const dx=e.clientX-drag.x,dy=e.clientY-drag.y;drag.x=e.clientX;drag.y=e.clientY;
      if(drag.rot)cam.orbit(dx,dy); else {views[drag.pi].x+=dx;views[drag.pi].y+=dy;}
      return true;}
    if(type==="up"||type==="cancel"){drag=null;return false;}
    if(type==="dblclick"){resetPane(paneOf(v.mesh,e.clientX));return true;}
    return false;
  }
  function onWheel(e,v){e.preventDefault();
    const r=v.mesh.getBoundingClientRect(),pi=(e.clientX-r.left)<r.width/2?0:1;
    const mx=e.clientX-r.left-paneX0(pi,r),my=e.clientY-r.top,vw=views[pi];
    const nk=Math.max(ZOOM_MIN,Math.min(ZOOM_MAX,vw.k*Math.exp(-e.deltaY*0.0015))),ef=nk/vw.k;
    vw.x=mx-ef*(mx-vw.x);vw.y=my-ef*(my-vw.y);vw.k=nk;}
  // The zoom pads are shared markup; a split answers them only while active. getMesh is called per click (the stage may not be sized yet)
  function wireZoomButtons(getMesh,schedule){
    for(const [sel,p,d] of [["#zLp",0,1],["#zLm",0,-1],["#zRp",1,1],["#zRm",1,-1]]){
      const b=document.querySelector(sel); if(b)b.addEventListener("click",()=>{if(active){zoomPane(getMesh(),p,d);schedule();}});}
  }
  const split={cam,paneOf,resetViews,resetView,resetPane,zoomPane,onPointer,onWheel,wireZoomButtons,
    get views(){return views;}, get drag(){return drag;}, set drag(d){drag=d;},
    get active(){return active;}, set active(v){active=v;}};
  return split;
}
