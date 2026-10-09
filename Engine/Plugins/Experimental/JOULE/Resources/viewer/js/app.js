"use strict";
import {M, connect, schedule, curFrames, curField} from "./model.js";
import {settings} from "./core/ramps.js";
import {initGL} from "./core/gl.js";
import {fitCanvas} from "./core/math.js";
import {lanesVisible} from "./components/lanes.js";

import {mode as fieldMode} from "./modes/field.js";
import {mode as genusMode} from "./modes/genus.js";
import {mode as solveMode} from "./modes/solve.js";
import {mode as xferMode} from "./modes/backtransfer.js";
import {mode as projectMode} from "./modes/projection.js";

const $ = s => document.querySelector(s);

// ---------- mode registry ----------
const MODES=[];            // registration order = rail order
const byId={};
let active=null;
let userPicked=false;      // a mode chosen by the user is never auto-switched away from
export function registerMode(m){
  if(byId[m.id]){console.warn("mode already registered:",m.id);return byId[m.id];}
  const reg=Object.assign({chrome:{},avail:()=>true,enter(){},exit(){},draw(){},
                           onPointer(){},onWheel(){},onKey(){}},m);
  MODES.push(reg);byId[m.id]=reg;return reg;
}
export function activeMode(){return active;}
export function setMode(id){
  const m=byId[id]; if(!m||m===active)return;
  if(!m.avail(M))return;                        // a disabled rail button can't be forced
  if(active){try{active.exit();}catch(e){console.error("mode exit failed",active.id,e);}}
  active=m;
  try{m.enter();}catch(e){console.error("mode enter failed",m.id,e);}
  syncRail();applyChrome();schedule();
}

// ---------- stage ----------
const meshC=$("#mesh"), mctx=meshC.getContext("2d"), glC=$("#glmesh");
let glctx=null;
function stageView(){
  const f=fitCanvas(meshC);                       // resizes (and thus clears) only on a real size change
  mctx.setTransform(f.dpr,0,0,f.dpr,0,0);         // modes draw in CSS px; w/h are CSS px
  if(!glctx)glctx=initGL(glC);
  return {mesh:meshC, glmesh:glC, mctx, glctx, w:f.w, h:f.h, dpr:f.dpr,
    clear(){mctx.save();mctx.setTransform(1,0,0,1,0,0);mctx.clearRect(0,0,meshC.width,meshC.height);mctx.restore();}};
}

// ---------- mode rail ----------
const rail=$("#mrail");
function buildRail(){
  rail.innerHTML="";
  for(const m of MODES){
    const b=document.createElement("button");
    b.className="mbtn";b.id="mbtn_"+m.id;b.type="button";
    b.title=m.label;b.setAttribute("role","radio");b.setAttribute("aria-label",m.label);
    b.innerHTML=m.icon||"";
    b.disabled=true;
    b.onclick=()=>{userPicked=true;setMode(m.id);};
    rail.appendChild(b);
  }
}
function syncRail(){
  let firstAvail=null;
  for(const m of MODES){
    const b=$("#mbtn_"+m.id); if(!b)continue;
    let ok=false; try{ok=!!m.avail(M);}catch(e){ok=false;}
    b.disabled=!ok;
    b.classList.toggle("on",active===m);
    b.setAttribute("aria-checked",active===m?"true":"false");
    if(ok&&!firstAvail)firstAvail=m;
  }
  // nothing picked yet: land on solve when it is up, else the first available mode
  if(!active&&firstAvail){
    const pref=(byId.solve&&byId.solve.avail(M))?byId.solve:firstAvail;
    setMode(pref.id);
  }
  // an auto-picked stand-in (genus/field events stream before the first frame) yields to the solve loop once it is up
  else if(active&&!userPicked&&byId.solve&&active!==byId.solve&&byId.solve.avail(M)){
    setMode("solve");
  }
}
const CHROME=[
  ["lanes","#lanes"],["ribbon","#ribbon"],["transport",".transport"],["right","#log"],
  ["inset","#insetbox"],["legend",".legend"],["badge",".badge"],
  ["zoom","#zoomL"],["zoom","#zoomR"]        // per-pane zoom buttons share one key (both or neither)
];
function applyChrome(){
  const c=(active&&active.chrome)||{};
  for(const [key,sel] of CHROME){const el=document.querySelector(sel);if(!el)continue;
    const on=key==="lanes"?(c[key]&&lanesVisible()):c[key];      // the lane strip only exists for multi-job solves
    el.style.display=on?"":"none";}
  for(const sel of ["#projpanel","#finepanel"]){const el=$(sel);if(el)el.style.display=(c.panel===sel)?"block":"none";}
  document.querySelector(".main").style.gridTemplateColumns=c.right?"1fr 360px":"1fr";
}

function elapsedStr(){if(!M.t0)return"";const s=((M.tDone||performance.now())-M.t0)/1000;
  return " · "+(s<60?s.toFixed(1)+"s":Math.floor(s/60)+"m"+String(Math.round(s%60)).padStart(2,"0")+"s");}
function setStatus(){
  const d=$("#dot"),s=$("#status"),b=$("#banner");
  if(M.status==="lost"){d.className="dot lost";s.textContent="connection lost — solve may have crashed"+elapsedStr();
    b.className="banner show";b.style.borderColor="var(--hot)";b.textContent="✕ connection lost";return;}
  if(M.done){d.className="dot done";const last=M.steps.filter(s=>s&&s.verdict&&s.verdict.accepted).length;
    s.textContent=`done · ${last} cut${last===1?"":"s"}`+elapsedStr();
    if(last===0){b.className="banner show";b.style.borderColor="var(--warn)";b.textContent="Stopped — no beneficial cut";}
    else b.className="banner";return;}
  d.className="dot live";const cur=M.steps.length;
  s.textContent=`streaming · step ${cur}`+(cur?`/${M.meta?M.meta.max_cuts:'?'}`:"")+elapsedStr();
}
setInterval(()=>{if(M.t0&&!M.done)setStatus();},250);   // tick the live compute timer even during long event-free gaps

const NUM=new Intl.NumberFormat("en-US");
function put(id,v){const el=$(id);if(!el)return;
  const t=(v==null?"—":NUM.format(v));if(el.textContent!==t)el.textContent=t;}
function updateResProbe(){
  const src=M.meshres.src, red=M.meshres.reduced;
  put("#rp_fv",src?src.V:null); put("#rp_ff",src?src.F:null);
  put("#rp_cv",red?red.V:null); put("#rp_cf",red?red.F:null);
  // voxel readout follows the playhead: the lattice the frame on screen was solved on, else the latest streamed
  const fr=curFrames()[M.playhead];
  const fd=(fr&&fr.topo!=null&&curField(fr.topo))||M.lastField, unit=$("#rp_vu");
  if(!fd){put("#rp_vl",null);put("#rp_vd",null);return;}
  if(fd.leaves&&fd.leaves.length){
    if(unit&&unit.textContent!=="leaves")unit.textContent="leaves";
    put("#rp_vl",fd.leaves.length);put("#rp_vd",fd.latdepth!=null?fd.latdepth:null);}
  else if(fd.res>0){
    if(unit&&unit.textContent!=="cells")unit.textContent="cells";   // uniform lattice has no leaves to count
    put("#rp_vl",fd.res*fd.res*fd.res);
    put("#rp_vd",fd.latdepth!=null?fd.latdepth:Math.round(Math.log2(fd.res)));}
  else {put("#rp_vl",null);put("#rp_vd",null);}
}

function render(structural){
  setStatus();
  if(structural){updateResProbe();syncRail();}
  else updateResProbe();
  if(!active)return;
  const view=stageView();
  try{active.draw(view,!!structural);}catch(e){console.error("mode draw failed",active.id,e);}
}

function fwdPointer(type,e){if(!active)return;
  try{active.onPointer(type,e,stageView());}catch(err){console.error("onPointer",active.id,err);}}
meshC.addEventListener("pointerdown",e=>fwdPointer("down",e));
meshC.addEventListener("pointermove",e=>fwdPointer("move",e));
meshC.addEventListener("pointerup",e=>fwdPointer("up",e));
meshC.addEventListener("pointercancel",e=>fwdPointer("cancel",e));
meshC.addEventListener("dblclick",e=>fwdPointer("dblclick",e));
meshC.addEventListener("wheel",e=>{if(!active)return;
  try{active.onWheel(e,stageView());}catch(err){console.error("onWheel",active.id,err);}},{passive:false});
addEventListener("keydown",e=>{
  if(/^(INPUT|SELECT|TEXTAREA)$/.test(e.target.tagName))return;   // never steal a field's keystrokes
  // digits 1..5 pick a mode directly; everything else belongs to the mode
  const n=parseInt(e.key,10);
  if(n>=1&&n<=MODES.length&&!e.ctrlKey&&!e.metaKey){userPicked=true;setMode(MODES[n-1].id);e.preventDefault();return;}
  if(!active)return;
  try{active.onKey(e);}catch(err){console.error("onKey",active.id,err);}});
addEventListener("resize",schedule);

// ---------- top-bar controls ----------
function wireBar(){
  const db=$("#dispbtn"),dm=$("#dispmenu");
  db.onclick=e=>{e.stopPropagation();dm.classList.toggle("open");};
  addEventListener("click",e=>{if(!dm.contains(e.target)&&e.target!==db)dm.classList.remove("open");});
  // color-scale state lives in core/ramps.js; the bar only writes it and asks for a repaint
  $("#autoscale").onchange=e=>{settings.autoScale=e.target.checked;schedule();};
  $("#errthresh").oninput=e=>{const v=parseFloat(e.target.value);if(isFinite(v)){settings.errThresh=v;schedule();}};
  $("#uvgthr").oninput=e=>{const v=parseFloat(e.target.value);if(isFinite(v)){settings.uvgradThr=v;schedule();}};
  $("#colorby").onchange=()=>schedule();
  for(const id of ["#scaf","#field","#voxel","#voxgrid","#cutplanes","#fsamples"])
    {const el=$(id);if(el)el.onchange=()=>schedule();}
  // reflect the markup defaults into the shared settings so the two can't drift
  settings.autoScale=$("#autoscale").checked;
  settings.errThresh=parseFloat($("#errthresh").value);
  settings.uvgradThr=parseFloat($("#uvgthr").value);
}

// ---------- boot ----------
registerMode(fieldMode);
registerMode(genusMode);
registerMode(solveMode);
registerMode(xferMode);
registerMode(projectMode);
buildRail();
wireBar();
applyChrome();
updateResProbe();
setStatus();
connect(render);
syncRail();
render(true);

// expose for the console + for the mode ports still landing
export {M, curFrames, MODES, byId as modesById, stageView, render};
