"use strict";
import {fmt} from "../core/format.js";
import {jobLanes} from "../model/lanes.js";
import {focusedLane} from "../model/session.js";
import {enterCandidate} from "../model/candidate.js";
import {PAL} from "../core/ramps.js";

const $=s=>document.querySelector(s);

function slitStr(s){return (s??null)!==null?`(seed ${s})`:"—";}

export function drawTris(ctx,W,H,uv,tris,colorFn){
  ctx.clearRect(0,0,W,H);
  let mnx=1e30,mny=1e30,mxx=-1e30,mxy=-1e30;
  // comparison form, not Math.min: NaN (insulated verts' undefined field UVs) must not poison the fit
  for(let i=0;i<uv.length;i+=2){const x=uv[i],y=uv[i+1];
    if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}
  const sc=0.94*Math.min(W/((mxx-mnx)||1),H/((mxy-mny)||1)),ox=(W-sc*(mxx-mnx))/2,oy=(H-sc*(mxy-mny))/2;
  const X=i=>ox+sc*(uv[2*i]-mnx),Y=i=>H-(oy+sc*(uv[2*i+1]-mny)), lw=Math.max(0.4,W*0.0006);
  for(let t=0;t<tris.length/3;t++){const a=tris[3*t],b=tris[3*t+1],c=tris[3*t+2];
    ctx.beginPath();ctx.moveTo(X(a),Y(a));ctx.lineTo(X(b),Y(b));ctx.lineTo(X(c),Y(c));ctx.closePath();
    const col=colorFn(t);if(col){ctx.fillStyle=col;ctx.fill();}
    ctx.strokeStyle='rgba(0,0,0,0.3)';ctx.lineWidth=lw;ctx.stroke();}
}
// per-face color fns for the views (shared by thumbnail + big canvas)
export function hoistColor(H,t){const v=H.hoisted[t];return v<0?'#333':PAL[v%PAL.length];}
export function atlasColor(atlas,t){const ch=atlas.chart,tr=atlas.tris,c=ch[tr[3*t]];return c===0?'#555':PAL[(c-1)%PAL.length];}

// The decision log in the right column, over one page's store/session; rebuilt only when the shell says the log is structurally stale
export function createTimeline(ctx){
  const {store,session,shell}=ctx;
  // A click that changes what the stage shows: mark the log structurally dirty and ask for one repaint.
  function relayout(){shell.dirty();shell.schedule();}

  function buildLog(){
    const scrollBox=$("#log"),log=$("#rtimeline");if(!log)return;
    const scroll=scrollBox?scrollBox.scrollTop:0;log.innerHTML="<h2>decision timeline</h2>";
    const frames=session.frames;
    const initFr=frames.filter(f=>f.track==="init");
    const kids={}; for(const id in store.scopes){const p=store.scopes[id].parent;(kids[p]=kids[p]||[]).push(+id);}
    const byScope={}; store.steps.forEach((st,si)=>{if(st)(byScope[st.scope]=byScope[st.scope]||[]).push(si);});
    function renderStep(si,indent){
      const st=store.steps[si];const ev=document.createElement("div");
      const v=st.verdict;ev.className="ev"+(v?(v.accepted?" acc":" rej"):"")+(session.inspect&&session.inspect.step===si?" open sel":"");
      ev.style.marginLeft=(indent*14)+"px";
      const sel=st.selected>=0?st.cands[st.selected]:null;
      const b=st.baseline;
      const bkey=b?(b.v0+(b.packw||0)*(b.pack0||0)):null;   // baseline packing-penalized key (ref to beat)
      ev.innerHTML=`<div class="h"><span class="t">step ${(st.local!=null?st.local:si)+1}</span><span class="s">${st.cands.filter(Boolean).length}/${st.n||0} cands${st.ts!=null?` · ${st.ts.toFixed(1)}s`:""}${st.tsDone!=null&&st.ts!=null?`+${(st.tsDone-st.ts).toFixed(1)}`:""}</span></div>
        <div class="r">${sel?("pick "+slitStr(sel.seed)):"scoring…"} ${v?`· <span class="${v.accepted?'acc':'rej'}">${v.accepted?'✔ committed':'✘ '+v.reason}</span>`:""}
        ${b?`<br><span style="color:var(--dim)">ref v0 <b style="color:#aeb9c6">${fmt(b.v0)}</b> = (1-K)·JOULE ${fmt(b.joule0)} + K·SD ${fmt(b.sd0)}${b.packw>0?` + ${b.packw}·pack ${fmt(b.pack0)}`:""} · must beat by ${fmt(b.thres)}</span>`:""}
        ${v?`<br>E ${fmt(v.joule_before)} → ${fmt(v.joule_after)}  <span style="color:var(--dim)">(1-K)·JOULE+K·SD</span>`:""}</div>
        <div class="cands"></div>`;
      const cc=ev.querySelector(".cands");
      st.cands.forEach((c,ci)=>{if(!c)return;const d=document.createElement("div");
        const insp=session.inspect&&session.inspect.step===si&&session.inspect.cand===ci;
        d.className="cand"+(ci===st.selected||insp?" win":"")+(c.valid?"":" bad");
        const its=c.iters&&c.iters.length?` · ${c.iters.length} its ▸`:"";
        // ΔE vs baseline on the packing-penalized key; beats iff ΔE <= -thres
        let dE=null,beats=false;
        if(b&&c.valid&&c.score!=null&&isFinite(c.score)){const key=c.score+(b.packw||0)*(c.pack!=null?c.pack:0);dE=key-bkey;beats=dE<=-b.thres;}
        const dEtxt=dE==null?"":` <span style="color:${beats?'#7fd08f':'#d99'}">Δ${dE>=0?'+':''}${dE.toFixed(4)}</span>`;
        d.innerHTML=`<span>${slitStr(c.seed)} <span style="color:var(--dim)">${c.valid?"":c.reason||""}${its}</span></span>
          <span class="sc">${c.score==null?"—":(+c.score).toFixed(4)}${dEtxt}</span>`;
        // full breakdown + why-lost in the hover title
        d.title = c.valid
          ? `blend ${fmt(c.score)} = (1-K)·JOULE ${fmt(c.joule)} + K·SD ${fmt(c.sd)}${b&&b.packw>0?`  (+${b.packw}·pack ${fmt(c.pack)})`:""}\n`+
            (b?`vs baseline v0 ${fmt(b.v0)}  →  ΔE ${dE>=0?'+':''}${fmt(dE)}  (needs ≤ -${fmt(b.thres)})\n`+
                (ci===st.selected?"\u2192 PICKED (best that beats baseline)"
                  :beats?"beats baseline but not the pick":"does NOT beat baseline by thres"):"")+
            (c.iters&&c.iters.length?"\n(click: scrub probe iterations)":"")
          : `rejected: ${c.reason}`;
        d.onclick=e=>{e.stopPropagation();session.bigView=null;enterCandidate(store,session,si,ci).then(()=>shell.notifyChange(true));};
        cc.appendChild(d);});
      ev.onclick=()=>{session.bigView=null;
        session.inspect=(session.inspect&&session.inspect.step===si&&session.inspect.cand==null)?null:{step:si,cand:null};relayout();};
      log.appendChild(ev);
    }
    function renderScope(id,indent){
      const sc=store.scopes[id]||{depth:indent,label:"scope "+id};
      if(id!==0||Object.keys(store.scopes).length>1){                      // scope header (skip for a lone main solve)
        const hd=document.createElement("div");
        hd.style.cssText=`margin:7px 0 2px ${indent*14}px;font-weight:600;color:var(--acc,#7cc7ff)`;
        hd.textContent=(indent?"↳ ":"")+sc.label+(sc.ts!=null?` · ${sc.ts.toFixed(1)}s`:""); log.appendChild(hd);
      }
      if(id===0){                                                      // init solve under main
        const ei=document.createElement("div");ei.className="ev";ei.style.marginLeft=((indent+1)*14)+"px";
        ei.innerHTML=`<div class="h"><span class="t">init solve</span><span class="s">${initFr.length} its</span></div>
          <div class="r">bijective relax · JOULE ${fmt(initFr.length?initFr[initFr.length-1].joule:null)}</div>`;
        ei.onclick=()=>{session.inspect=null;const idx=session.frames.lastIndexOf(initFr[initFr.length-1]);
          if(idx>=0)session.playhead=idx;relayout();};
        log.appendChild(ei);
      }
      (byScope[id]||[]).forEach(si=>renderStep(si,indent+1));
      if(store.hoist[id]){                                             // this scope's OWN kept-vs-hoisted (faithful hierarchy)
        const H=store.hoist[id];const sel=session.bigView&&session.bigView.kind==='hoist'&&session.bigView.scope===id;
        const ev=document.createElement("div");ev.className="ev"+(sel?" open sel":"");
        ev.style.cssText="cursor:pointer;margin-left:"+((indent+1)*14)+"px";
        ev.innerHTML=`<div class="h"><span class="t">◆ kept vs hoisted</span><span class="s">${H.nislands} hoisted · click ▸</span></div>
          <div class="r"><span style="color:#666">gray</span> kept · <span style="color:#7cc7ff">colored</span> hoisted to the islands below</div>`;
        const cv=document.createElement("canvas");cv.width=240;cv.height=170;
        cv.style.cssText="width:100%;margin-top:4px;background:#0d0d0d;border-radius:4px";
        ev.appendChild(cv);
        ev.onclick=()=>{session.bigView=sel?null:{kind:'hoist',scope:id};session.inspect=null;relayout();};
        log.appendChild(ev);
        drawTris(cv.getContext('2d'),cv.width,cv.height,H.uv,H.tris,t=>hoistColor(H,t));
      }
      (kids[id]||[]).sort((a,b)=>a-b).forEach(c=>renderScope(c,indent+1));
    }
    const roots=Object.keys(store.scopes).map(Number).filter(id=>!(store.scopes[id].parent in store.scopes)).sort((a,b)=>a-b);
    let drawRoots=roots.filter(id=>id!==0||roots.length===1||(byScope[0]&&byScope[0].length));
    if(jobLanes(store).length>1)drawRoots=[focusedLane(store,session).scope];   // multi-job solve: the log is the focused lane's tree
    drawRoots.forEach(r=>renderScope(r,0));
    // FINAL view: the packed atlas (after the whole hierarchy). Kept-vs-hoisted is per-scope (above, in the tree).
    if(store.atlas){
      const ch=store.atlas.chart,nch=1+(ch.length?Math.max.apply(null,ch):0);
      const sel=session.bigView&&session.bigView.kind==='atlas';
      const ev=document.createElement("div");ev.className="ev"+(sel?" open sel":"");ev.style.cursor="pointer";
      ev.innerHTML=`<div class="h"><span class="t">◆ packed atlas</span><span class="s">${nch} charts · click ▸</span></div>
        <div class="r">tight scanline pack · main + all islands (uniform texel density)</div>`;
      const cv=document.createElement("canvas");cv.width=260;cv.height=230;
      cv.style.cssText="width:100%;margin-top:4px;background:#0d0d0d;border-radius:4px";
      ev.appendChild(cv);
      ev.onclick=()=>{session.bigView=sel?null:{kind:'atlas'};session.inspect=null;relayout();};
      log.appendChild(ev);
      drawTris(cv.getContext('2d'),cv.width,cv.height,store.atlas.uv,store.atlas.tris,t=>atlasColor(store.atlas,t));
    }
    if(scrollBox)scrollBox.scrollTop=scroll;   // keep the user's scroll position across rebuilds
  }

  // The mode's draw calls this with the shell's structural flag: rebuild only when the model actually changed shape.
  function syncLog(structural){ if(structural)buildLog(); }
  return {buildLog,syncLog};
}
