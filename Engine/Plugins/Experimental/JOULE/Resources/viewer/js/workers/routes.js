"use strict";
import {routeAll} from "../components/dofmap.js";

self.onmessage=ev=>{
  const d=ev.data||{};
  if(d.cmd!=="routes")return;
  try{
    const g={n:d.rowptr.length-1,rowptr:d.rowptr,edges:d.edges,w:d.w};
    const res=routeAll(g,d.pairA,d.pairB,(done,total)=>self.postMessage({t:"progress",token:d.token,done,total}));
    self.postMessage({t:"done",token:d.token,lengths:res.lengths,pathPtr:res.pathPtr,
                      pathNodes:res.pathNodes,severed:res.severed},
      [res.lengths.buffer,res.pathPtr.buffer,res.pathNodes.buffer]);
  }catch(err){
    self.postMessage({t:"error",token:d.token,message:(err&&err.message)||String(err)});}
};
