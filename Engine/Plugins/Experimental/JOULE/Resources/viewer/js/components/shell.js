"use strict";
// The shell: the one owner of the page's chrome. It builds the mode rail, applies each mode's chrome descriptor
// after every repaint, keeps the status chip / banner / res probe / legend / right-column tab, reads the display
// menu, and coalesces repaints. Render state (the owed structural rebuild of the decision log) lives here, not in
// the session. Modes never touch these elements: they return a descriptor and call the few setters below.
import {CUT_COUNT} from "../model/store.js";
import {curFrames, curField} from "../model/session.js";
import {settings} from "../core/ramps.js";
import {initGL} from "../core/gl.js";
import {fitCanvas} from "../core/math.js";

const $ = s => document.querySelector(s);
const NUM=new Intl.NumberFormat("en-US");

// chrome key -> element; the two zoom pads share one key (both or neither) and show as flex (their CSS default is none)
const CHROME=[
  ["lanes","#lanes",""],["ribbon","#ribbon",""],["transport",".transport",""],["right","#log",""],
  ["inset","#insetbox",""],["legend",".legend",""],["badge",".badge",""],
  ["zoom","#zoomL","flex"],["zoom","#zoomR","flex"]
];
const PANELS=["#projpanel","#finepanel"];   // the mode-owned floating panels declared in the markup; chrome.panel names the visible one
const DISPLAY_TOGGLES=["#scaf","#field","#voxel","#voxgrid","#cutplanes","#fsamples"];

export function createShell(ctx){
  const {store,session,stream}=ctx;
  const MODES=[], byId={};
  let active=null;
  let userPicked=false;      // a mode chosen by the user is never auto-switched away from
  let structuralOwed=true;   // the decision log must be rebuilt on the next repaint (set by structural events and by the modes)
  let pending=false;
  let lanesVisible=()=>false;
  let rightTab="timeline";

  // ---------- stage ----------
  const meshC=$("#mesh"), mctx=meshC.getContext("2d"), glC=$("#glmesh"), stage=$(".stage");
  let glctx=null;
  function stageView(){
    const f=fitCanvas(meshC);                       // resizes (and thus clears) only on a real size change
    mctx.setTransform(f.dpr,0,0,f.dpr,0,0);         // modes draw in CSS px; w/h are CSS px
    if(!glctx)glctx=initGL(glC);
    return {store,session,shell,mesh:meshC, glmesh:glC, mctx, glctx, w:f.w, h:f.h, dpr:f.dpr,
      clear(){mctx.save();mctx.setTransform(1,0,0,1,0,0);mctx.clearRect(0,0,meshC.width,meshC.height);mctx.restore();}};
  }

  // ---------- repaint ----------
  function schedule(){if(pending)return;pending=true;
    requestAnimationFrame(()=>{pending=false;render();});}
  function notifyChange(structural){if(structural)structuralOwed=true;render();}
  function dirty(){structuralOwed=true;}

  // ---------- modes ----------
  function registerMode(m){
    if(byId[m.id]){console.warn("mode already registered:",m.id);return byId[m.id];}
    const reg=Object.assign({chrome:()=>({}),avail:()=>true,init(){},enter(){},exit(){},draw(){},
                             onPointer(){},onWheel(){},onKey(){}},m);
    if(typeof reg.chrome!=="function"){const c=reg.chrome;reg.chrome=()=>c;}
    MODES.push(reg);byId[m.id]=reg;
    try{reg.init(ctx);}catch(e){console.error("mode init failed",m.id,e);}
    return reg;
  }
  function setMode(id){
    const m=byId[id]; if(!m||m===active)return;
    if(!m.avail(store))return;                    // a disabled rail button can't be forced
    const v=stageView();
    if(active){try{active.exit(v);}catch(e){console.error("mode exit failed",active.id,e);}}
    active=m;                                     // a mode switch is not structural: the decision log keeps its last build
    try{m.enter(v);}catch(e){console.error("mode enter failed",m.id,e);}
    syncRail();applyChrome();schedule();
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
      let ok=false; try{ok=!!m.avail(store);}catch(e){ok=false;}
      b.disabled=!ok;
      b.classList.toggle("on",active===m);
      b.setAttribute("aria-checked",active===m?"true":"false");
      if(ok&&!firstAvail)firstAvail=m;
    }
    // nothing picked yet: land on solve when it is up, else the first available mode
    if(!active&&firstAvail){
      const pref=(byId.solve&&byId.solve.avail(store))?byId.solve:firstAvail;
      setMode(pref.id);
    }
    // an auto-picked stand-in (genus/field events stream before the first frame) yields to the solve loop once it is up
    else if(active&&!userPicked&&byId.solve&&active!==byId.solve&&byId.solve.avail(store)){
      setMode("solve");
    }
  }

  // ---------- chrome ----------
  function applyChrome(){
    const c=(active&&active.chrome(stageView()))||{};
    for(const [key,sel,shown] of CHROME){const el=document.querySelector(sel);if(!el)continue;
      const on=key==="lanes"?(c[key]&&lanesVisible()):c[key];      // the lane strip only exists for multi-job solves
      el.style.display=on?shown:"none";}
    for(const sel of PANELS){const el=$(sel);if(el)el.style.display=(c.panel===sel)?"block":"none";}
    document.querySelector(".main").style.gridTemplateColumns=c.right?"1fr 360px":"1fr";
    applyRightTab(!!c.rightTabs);
  }
  function applyRightTab(tabs){
    const show=(id,v)=>{const el=$(id);if(el)el.style.display=v?"":"none";};
    const showErr=tabs&&rightTab==="error", showMem=tabs&&rightTab==="memory", showTL=!tabs||rightTab==="timeline";
    show("#rtabs",tabs); show("#rtimeline",showTL); show("#rhist",showErr); show("#rmem",showMem);
    const tog=(id,v)=>{const b=$(id);if(b)b.classList.toggle("on",v);};
    tog("#tabTL",showTL); tog("#tabERR",showErr); tog("#tabMEM",showMem);
  }

  // ---------- status chip, banner, res probe, legend ----------
  // Elapsed solve time from the capture clock: the last event's ts, frozen by done. A reloaded page reads the same.
  function elapsedStr(){const s=store.done?store.tsDone:store.tsMax; if(s==null)return"";
    return " · "+(s<60?s.toFixed(1)+"s":Math.floor(s/60)+"m"+String(Math.round(s%60)).padStart(2,"0")+"s");}
  function setStatus(){
    const d=$("#dot"),s=$("#status"),b=$("#banner");
    if(stream.status==="lost"){d.className="dot lost";s.textContent="connection lost — solve may have crashed"+elapsedStr();
      b.className="banner show";b.style.borderColor="var(--hot)";b.textContent="✕ connection lost";return;}
    if(store.done){d.className="dot done";const last=CUT_COUNT(store);
      s.textContent=`done · ${last} cut${last===1?"":"s"}`+elapsedStr();
      if(last===0){b.className="banner show";b.style.borderColor="var(--warn)";b.textContent="Stopped — no beneficial cut";}
      else b.className="banner";return;}
    d.className="dot live";const cur=store.steps.length;
    s.textContent=`streaming · step ${cur}`+(cur?`/${store.meta?store.meta.max_cuts:'?'}`:"")+elapsedStr();
  }
  function put(id,v){const el=$(id);if(!el)return;
    const t=(v==null?"—":NUM.format(v));if(el.textContent!==t)el.textContent=t;}
  function updateResProbe(){
    const src=store.meshres.src, red=store.meshres.reduced;
    put("#rp_fv",src?src.V:null); put("#rp_ff",src?src.F:null);
    put("#rp_cv",red?red.V:null); put("#rp_cf",red?red.F:null);
    // voxel readout follows the playhead: the lattice the frame on screen was solved on, else the latest streamed
    const fr=curFrames(store,session)[session.playhead];
    const fd=(fr&&fr.topo!=null&&curField(store,session,fr.topo))||store.lastField, unit=$("#rp_vu");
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
  function setLegend(label,lo,hi){
    const L=$("#leglbl"),a=$("#leglo"),b=$("#leghi"); if(!L)return;
    L.textContent=label; if(a)a.textContent=lo; if(b)b.textContent=hi;
  }
  function setBadge(html){const b=$("#badge"); if(b)b.innerHTML=html||"";}

  // ---------- display menu + colour scale ----------
  const chk=id=>{const el=$(id);return !!(el&&el.checked);};
  function readDisplay(){
    const cb=$("#colorby");
    return {colorBy:(cb&&cb.value)||"blend",
            scaffold:chk("#scaf"), field:chk("#field"), voxel:chk("#voxel"),
            voxgrid:chk("#voxgrid"), cutplanes:chk("#cutplanes"), samples:chk("#fsamples")};
  }
  function toggleDisplay(id){const cb=$(id);if(cb){cb.checked=!cb.checked;}}

  // ---------- render ----------
  // The rail follows availability on EVERY repaint: a payload landing between a structural event and its coalesced
  // repaint cannot consume the structural flag and leave the xfer/project buttons disabled after done.
  function render(){
    setStatus();
    updateResProbe();syncRail();
    if(!active)return;
    // Chrome first, then the fit: the stage canvas takes the layout the mode is about to draw into, and a canvas inside hidden chrome never fits to 0 x 0
    applyChrome();
    const view=stageView(), structural=structuralOwed;
    structuralOwed=false;
    try{active.draw(view,structural);}catch(e){console.error("mode draw failed",active.id,e);}
  }

  // ---------- input ----------
  function wire(){
    const fwdPointer=(type,e)=>{if(!active)return;
      try{active.onPointer(type,e,stageView());}catch(err){console.error("onPointer",active.id,err);}};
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
      try{active.onKey(e);}catch(err){console.error("onKey",active.id,err);}});   // no stageView(): a key must not refit the stage
    addEventListener("resize",schedule);

    const db=$("#dispbtn"),dm=$("#dispmenu");
    db.onclick=e=>{e.stopPropagation();dm.classList.toggle("open");};
    addEventListener("click",e=>{if(!dm.contains(e.target)&&e.target!==db)dm.classList.remove("open");});
    // color-scale state lives in core/ramps.js; the bar only writes it and asks for a repaint
    $("#autoscale").onchange=e=>{settings.autoScale=e.target.checked;schedule();};
    $("#errthresh").oninput=e=>{const v=parseFloat(e.target.value);if(isFinite(v)){settings.errThresh=v;schedule();}};
    $("#colorby").onchange=()=>schedule();
    for(const id of DISPLAY_TOGGLES){const el=$(id);if(el)el.onchange=()=>schedule();}
    // reflect the markup defaults into the shared settings so the two can't drift
    settings.autoScale=$("#autoscale").checked;
    settings.errThresh=parseFloat($("#errthresh").value);
    // the right column's tabs (shown when the active mode's chrome asks for them)
    const tab=(id,name)=>{const b=$(id);if(b)b.onclick=()=>{rightTab=name;applyChrome();schedule();};};
    tab("#tabTL","timeline");tab("#tabERR","error");tab("#tabMEM","memory");
  }

  const shell={
    stage, stageView, schedule, notifyChange, dirty, registerMode, setMode, buildRail, wire, render, applyChrome,
    setLegend, setBadge, readDisplay, toggleDisplay, settings,
    activeMode:()=>active, modes:()=>MODES,
    get rightTab(){return rightTab;}, set rightTab(v){rightTab=v;applyChrome();},
    setLanesVisible(fn){lanesVisible=fn;}
  };
  return shell;
}
