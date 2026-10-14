"use strict";
// Which frame is on screen: the inspected candidate's probe frame (or its snapshot), the packed atlas in the big
// view, else the focused lane's frame at the playhead. solve and the inset each had a copy; the solve view also falls
// back to the last lane frame when a candidate has no geometry yet and says why in a banner.
import {sameFill} from "./colorsrc.js";

export function pickFrame(store,session,opts){
  const o=opts||{};
  let fr=null,tid=null,uv=null,vpe=null,Kb=null,Uc=null,sdpe=null,comb=null,candMsg=null;
  if(session.bigView&&session.bigView.kind==='atlas'&&store.atlas&&store.topo.atlas)
    return {fr:null,tid:"atlas",uv:store.atlas.uv,vpe:null,Kb:null,Uc:null,sdpe:null,comb:null,candMsg:null};
  if(session.inspect&&session.inspect.cand!=null){
    const st=store.steps[session.inspect.step],c=st&&st.cands[session.inspect.cand];
    if(!c)return null;
    if(c.iters&&c.iters.length){fr=c.iters[Math.min(session.playhead,c.iters.length-1)];
      tid=fr.topo;uv=fr.uv;vpe=fr.vpe;Kb=fr.K;Uc=fr.U;sdpe=fr.sdpe;comb=fr.comb;}
    else{tid=c.topo;uv=c.uv;vpe=c.vpe;Kb=c.K;Uc=c.U;sdpe=c.sdpe;comb=c.comb;}
    if(o.fallback){
      // Always surface WHY a rejected candidate lost, even though its (failed) geometry renders regardless.
      if(!c.valid)candMsg="rejected: "+(c.reason||"?")+"  (showing the failed geometry)";
      // Only truly-missing geometry falls back to the base mesh (rare now that enterCandidate awaits the bin).
      if(!(tid!=null&&store.topo[tid]&&uv)){
        const bf=session.frames[session.frames.length-1];
        if(bf){tid=bf.topo;uv=bf.uv;vpe=bf.vpe;Kb=bf.K;Uc=bf.U;sdpe=bf.sdpe;comb=bf.comb;fr=bf;}
        candMsg=c.valid?"probe geometry loading…":("rejected: "+(c.reason||"?")+"  (no geometry — base mesh)");
      }}}
  else{fr=session.frames[session.playhead];
    if(!fr)return o.fallback?null:{fr:null,tid:null,uv:null,vpe:null,Kb:null,Uc:null,sdpe:null,comb:null,candMsg:null};
    tid=fr.topo;uv=fr.uv;vpe=fr.vpe;Kb=fr.K;Uc=fr.U;sdpe=fr.sdpe;comb=fr.comb;}
  return {fr,tid,uv,vpe,Kb,Uc,sdpe,comb,candMsg};
}

// The VBO cache key of a coloured fill: frame arrays, colour settings and the derived scales; equal keys = same pixels
export function fillKey(p,src,disp,settings){
  return {tid:p.tid,uv:src.uv,vpe:src.vpe,sdpe:src.sdpe,comb:src.comb,Kb:p.Kb,colorBy:disp.colorBy,voxel:disp.voxel,field:disp.field,
    autoScale:settings.autoScale,errThresh:settings.errThresh,
    rs:src.resid?src.resid.scale:0,bs:src.blendF?src.blendF.scale:0,rk:src.resid?src.resid.kind:null};
}
export {sameFill};
