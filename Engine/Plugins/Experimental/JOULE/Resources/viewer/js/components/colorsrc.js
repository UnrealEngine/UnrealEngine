"use strict";
import {isReal, isResid, voxIds, fieldUVof, realField, uvgradField, densityField,
        residualField, blendField, residRGB, triColorRGB, sdTri} from "../core/metrics.js";
import {voxColorRGB, errColorRGB} from "../core/ramps.js";

// canvas 2D does not resolve CSS var(): the literal-value UI palette every canvas drawer imports
export const UI={cool:"#3aa6ff", hot:"#ff5a3c", ok:"#46d39a", warn:"#ffcf4a",
                 muted:"#6b7886", dim:"#3a4452", text:"#c9d3de",
                 mono:"ui-monospace,Menlo,Consolas,monospace"};

// The one colour-source cascade for a frame: a = {tid, fld (the snapshot behind THIS frame), topo, F, rest, uv, U, vpe,
// sdpe, comb, K, disp (the display menu), dim (meta.dim: production used the dimensionless blend)}
export function triColorSource(a){
  const d=a.disp, colorBy=d.colorBy, fld=a.fld, topo=a.topo;
  let uv=a.uv, vpe=a.vpe, sdpe=a.sdpe, comb=a.comb;
  if(d.field){const f=fieldUVof(fld,a.U); if(f){uv=f;vpe=null;sdpe=null;comb=null;}}
  const fvox=(d.voxel&&fld)?voxIds(fld):null;                       // per-tri voxel id (alt coloring)
  // REAL (streamed) energies first: vol=vpe, sd=sdpe, blend=comb -- displayed verbatim, never re-derived.
  const realF=(!d.voxel&&!d.field&&isReal(colorBy))?realField(colorBy,vpe,sdpe,comb):null;
  const resid = d.voxel ? null
    : realF ? realF                                                  // REAL streamed SD / Vol / Combined
    : colorBy==="uvgrad" ? uvgradField(topo,fld,uv)
    : colorBy==="density" ? densityField(topo,uv)
    : isResid(colorBy) ? residualField(fld,a.U,colorBy) : null;      // ARTIFICIAL: re-derived
  // Fallback ONLY when the frame didn't stream the real Combined (air pass / legacy log).
  const blendF=(!realF&&!d.voxel&&colorBy==="blend"&&!!a.dim&&a.F&&uv)
    ? blendField(a.F,a.rest,uv,vpe,a.K) : null;
  return {uv,vpe,sdpe,comb,fvox,realF,resid,blendF};
}

// The per-triangle fill colour for a frame: voxel id, a derived/real field, the client blend fallback, else the SD ramp.
// One decision for the UV fills (gl.js), the inset and anything else that paints the chart; returns (i, rgb) -> void.
export function fillColorAt(src,F,rest,uv,K,colorBy){
  const {fvox,resid,blendF,vpe}=src;
  if(fvox)return (i,rgb)=>voxColorRGB(fvox[i],rgb,0);
  if(resid)return (i,rgb)=>residRGB(resid,i,rgb,0);
  if(blendF)return (i,rgb)=>errColorRGB(blendF.val[i],blendF.scale,rgb,0);
  const vp=colorBy==="sd"?null:vpe;
  return (i,rgb)=>{const t=3*i,a=F[t],b=F[t+1],c=F[t+2];
    const sd=uv?sdTri([rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],
        [rest[3*c],rest[3*c+1],rest[3*c+2]],[uv[2*a],uv[2*a+1]],[uv[2*b],uv[2*b+1]],[uv[2*c],uv[2*c+1]]):4;
    triColorRGB(sd,vp?vp[i]:null,K,rgb,0);};
}

// Two fill keys (components/framesource.js fillKey) describe the same pixels: compare by identity/value, never join() the arrays
export function sameFill(o,k){
  return !!o&&o.tid===k.tid&&o.uv===k.uv&&o.vpe===k.vpe&&o.sdpe===k.sdpe&&o.comb===k.comb&&o.Kb===k.Kb&&o.colorBy===k.colorBy&&
    o.voxel===k.voxel&&o.field===k.field&&o.autoScale===k.autoScale&&o.errThresh===k.errThresh&&o.rs===k.rs&&o.bs===k.bs&&o.rk===k.rk;
}
