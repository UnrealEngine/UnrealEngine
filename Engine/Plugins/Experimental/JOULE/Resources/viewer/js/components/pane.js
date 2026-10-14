"use strict";
// OrbitPane: the 3D pane a mode owns when it looks at a rest surface. One camera, one pan/zoom view, a bounding-ball
// fit (constant scale under rotation, so orbiting never makes the view breathe), the input idiom (drag orbits,
// shift/middle-drag pans, wheel zooms cursor-anchored, double-click resets, a still click under 4 px / 250 ms is a
// pick) and a per-fit path cache. field and genus were two copies of this.
import {makeCamera, makeView, applyWheelZoom, fitView, pickMeshAt, radiusFrom} from "../core/math.js";

const PICK_PX=4;          // a pointer that moved further was an orbit, not a pick
const PICK_MS=250;        // ... or one held longer
const FIT_PAD=34;         // keeps the bounding ball clear of the stage edge and the bottom readout line

const now=()=>(typeof performance!=="undefined"?performance.now():Date.now());

export function createOrbitPane(opts){
  const o=opts||{};
  const cam=makeCamera(o.pitch==null?0.5:o.pitch,o.yaw==null?0.6:o.yaw);
  const view=makeView();
  let drag=null;                       // {x,y,x0,y0,t0,pan,moved}
  let fit=null;                        // last draw's {ox,oy,s}: the click hit-test maps through this
  let pc=null,pcSig="";                // path cache, valid for one (fit, camera, data) signature

  // Bounding ball of a rest array, optionally grown by extra boxes (leaf boxes, the other components)
  function ball(bb,extraBoxes){
    const c=[(bb[0]+bb[3])/2,(bb[1]+bb[4])/2,(bb[2]+bb[5])/2];
    let R=Math.max(radiusFrom(c,bb),1e-9);
    for(const eb of (extraBoxes||[]))if(eb)R=Math.max(R,radiusFrom(c,eb));
    return {c,R};
  }
  // Screen mapping for this frame: pivot on the ball, fit it, remember it for picking. Returns {ox,oy,s,k,pr,SX,SY,sig,PC}
  function frame(v,fb,sigExtra){
    cam.setPivot(fb.c);
    const f=fitView([-fb.R,-fb.R,fb.R,fb.R],v.w,v.h,FIT_PAD,0);
    fit={ox:f.ox,oy:f.oy,s:f.s};
    const ox=f.ox, oy=f.oy, s=f.s, k=view.k, pr=cam.project;
    const sig=cam.rot[0]+","+cam.rot[1]+"|"+fb.c[0]+","+fb.c[1]+","+fb.c[2]+"|"+ox+","+oy+","+s+"|"+(sigExtra||"");
    if(sig!==pcSig){pcSig=sig;pc={};}
    return {ox,oy,s,k,pr,SX:p=>ox+s*p[0],SY:p=>oy-s*p[1],sig,PC:pc};
  }
  function transform(ctx){ctx.translate(view.x,view.y);ctx.scale(view.k,view.k);}
  function toScreen(x,y,z){const p=cam.project(x,y,z);const f=fit,k=view.k;
    return [view.x+k*(f.ox+f.s*p[0]), view.y+k*(f.oy-f.s*p[1])];}
  function reset(){cam.rot[0]=o.pitch==null?0.5:o.pitch;cam.rot[1]=o.yaw==null?0.6:o.yaw;view.k=1;view.x=0;view.y=0;}

  // Returns "pick" with the client coords when the gesture was a click, else null (the mode repaints either way)
  function onPointer(type,e,v){
    if(type==="down"){drag={x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,t0:now(),pan:e.button===1||e.shiftKey,moved:false};
      try{v.mesh.setPointerCapture(e.pointerId);}catch(_){} return null;}
    if(type==="move"){if(!drag)return null;
      const dx=e.clientX-drag.x, dy=e.clientY-drag.y;
      drag.x=e.clientX;drag.y=e.clientY;
      if(Math.hypot(e.clientX-drag.x0,e.clientY-drag.y0)>PICK_PX)drag.moved=true;
      if(drag.pan){view.x+=dx;view.y+=dy;}else cam.orbit(dx,dy);
      return "moved";}
    if(type==="up"||type==="cancel"){
      const d=drag;drag=null;
      if(type!=="up"||!d||!fit)return null;
      if(d.moved||now()-d.t0>PICK_MS)return null;                   // that was an orbit, not a pick
      if(Math.hypot(e.clientX-d.x0,e.clientY-d.y0)>PICK_PX)return null;
      const rect=v.mesh.getBoundingClientRect();
      return {pick:true,mx:e.clientX-rect.left,my:e.clientY-rect.top};}
    if(type==="dblclick"){reset();return "reset";}
    return null;
  }
  function onWheel(e,v){e.preventDefault();applyWheelZoom(view,e,v.mesh.getBoundingClientRect());}
  // Nearest mesh among items [{rest,...}] under a client point, in CSS px
  function pickMesh(items,mx,my,maxDist){return fit?pickMeshAt(items,mx,my,toScreen,maxDist==null?14:maxDist):null;}

  return {cam,view,ball,frame,transform,toScreen,reset,onPointer,onWheel,pickMesh,get fit(){return fit;}};
}
