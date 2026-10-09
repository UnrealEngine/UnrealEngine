"use strict";
import {M, curField} from "../model.js";
import {isReal, isResid, voxIds, fieldUVof, realField, wzeroField, uvgradField, densityField,
        residualField, blendField} from "../core/metrics.js";

const $=s=>document.querySelector(s);
const chk=id=>{const el=$(id);return !!(el&&el.checked);};

export const UI={cool:"#3aa6ff", hot:"#ff5a3c", ok:"#46d39a", warn:"#ffcf4a",
                 muted:"#6b7886", dim:"#3a4452", text:"#c9d3de",
                 mono:"ui-monospace,Menlo,Consolas,monospace"};

// app.js wires these to schedule(); the draw paths read their DOM state (the old handlers' globals).
export function readDisplay(){
  const cb=$("#colorby");
  return {colorBy:(cb&&cb.value)||"blend",
          scaffold:chk("#scaf"), field:chk("#field"), voxel:chk("#voxel"),
          voxgrid:chk("#voxgrid"), cutplanes:chk("#cutplanes"), samples:chk("#fsamples")};
}

let _fuv=null;
function fieldUV(tid,U){
  const fd=curField(tid); if(!fd||!U)return null;
  if(_fuv&&_fuv.tid===tid&&_fuv.U===U&&_fuv.fd===fd)return _fuv.val;
  const val=fieldUVof(tid,U); if(!val)return null;
  _fuv={tid,U,fd,val}; return val;
}

export function triColorSource(a){
  const tid=a.tid, d=a.disp, colorBy=d.colorBy;
  let uv=a.uv, vpe=a.vpe, sdpe=a.sdpe, comb=a.comb;
  if(d.field){const f=fieldUV(tid,a.U); if(f){uv=f;vpe=null;sdpe=null;comb=null;}}
  const fld=curField(tid);                                            // the snapshot behind THIS frame, not the latest
  const fvox=(d.voxel&&fld)?voxIds(fld):null;                       // per-tri voxel id (alt coloring)
  // REAL (streamed) energies first: vol=vpe, sd=sdpe, blend=comb -- displayed verbatim, never re-derived.
  const realF=(!d.voxel&&!d.field&&isReal(colorBy))?realField(colorBy,vpe,sdpe,comb):null;
  const resid = d.voxel ? null
    : realF ? realF                                                  // REAL streamed SD / Vol / Combined
    : colorBy==="wzero" ? wzeroField(tid)
    : colorBy==="uvgrad" ? uvgradField(tid,uv,"uvgrad")
    : colorBy==="density" ? densityField(tid,uv)
    : isResid(colorBy) ? residualField(tid,a.U,colorBy) : null;      // ARTIFICIAL: re-derived
  // Fallback ONLY when the frame didn't stream the real Combined (air pass / legacy log).
  const blendF=(!realF&&!d.voxel&&colorBy==="blend"&&!!(M.meta&&M.meta.dim)&&a.F&&uv)
    ? blendField(a.F,a.rest,uv,vpe,a.K) : null;
  return {uv,vpe,sdpe,comb,fvox,realF,resid,blendF};
}
