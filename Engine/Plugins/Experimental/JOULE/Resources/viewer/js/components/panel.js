"use strict";
// Floating panels and chip strips: the `.ppanel` box a mode drops on the stage (dragged by its header) and the
// `.gchips` selector strip at the top. Three modes had their own copy of the header drag.

// Drag `el` by `handle` (the .ppanel header advertises cursor:move)
export function makeDraggable(el,handle){
  let d=null;
  handle.addEventListener("pointerdown",e=>{const cs=getComputedStyle(el);
    d={x:e.clientX,y:e.clientY,l:el.offsetLeft,t:el.offsetTop,cssL:parseFloat(cs.left)||0,cssT:parseFloat(cs.top)||0};
    handle.setPointerCapture(e.pointerId);e.preventDefault();});
  handle.addEventListener("pointermove",e=>{if(!d)return;
    el.style.left=(d.l+e.clientX-d.x)+"px";el.style.top=(d.t+e.clientY-d.y)+"px";el.style.right="auto";});
  handle.addEventListener("pointerup",()=>{d=null;});
  handle.addEventListener("pointercancel",()=>{d=null;});
}

// A hidden .ppanel appended to host with the given header and body markup; the header drags it
export function createPanel(host,opts){
  const o=opts||{};
  const el=document.createElement("div");
  el.className="ppanel"+(o.className?" "+o.className:"");
  el.style.display="none";
  el.innerHTML='<div class="hd" data-drag>'+(o.title||"")+'</div>'+(o.html||"");
  makeDraggable(el,el.querySelector("[data-drag]"));
  if(host)host.appendChild(el);
  return {el, q:s=>el.querySelector(s), show(v){el.style.display=v?"block":"none";}, destroy(){if(el.parentNode)el.parentNode.removeChild(el);}};
}

// The centred chip strip; rebuild(chips) takes [{label, title, on, className, onClick}] and shows the strip when there is more than one
export function createChipStrip(host){
  const el=document.createElement("div");
  el.className="gchips";el.style.display="none";
  if(host)host.appendChild(el);
  let sig=null;
  function rebuild(chips,minShown){
    const s=chips.map(c=>c.label+"|"+(c.on?1:0)+"|"+(c.className||"")).join(",");
    if(s===sig)return;
    sig=s;el.innerHTML="";
    for(const c of chips){
      const b=document.createElement("button");
      b.type="button";b.className="gchip"+(c.on?" on":"")+(c.className?" "+c.className:"");
      b.textContent=c.label;b.title=c.title||"";b.onclick=c.onClick;
      el.appendChild(b);}
    el.style.display=chips.length>(minShown==null?1:minShown)?"flex":"none";
  }
  return {el, rebuild, show(v){el.style.display=v?"flex":"none"; if(!v)sig=null;}, get count(){return el.childElementCount;}};
}
