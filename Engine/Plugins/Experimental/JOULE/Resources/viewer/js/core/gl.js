"use strict";
import {voxColorRGB, errColorRGB} from "./ramps.js";
import {residRGB, triColorRGB, sdTri} from "./metrics.js";

export const CHECKER_GLSL=`
  vec3 jouleChecker(vec2 uvc){
    float k=mod(floor(uvc.x)+floor(uvc.y),2.0);
    vec3 base= k>0.5 ? vec3(0.94,0.94,0.97) : vec3(0.13,0.15,0.21);
    vec2 fr=fract(uvc); vec2 dd=min(fr,1.0-fr);
    float line=smoothstep(0.06,0.0,min(dd.x,dd.y));                     // UV grid lines
    float ctr=smoothstep(0.5,0.0,min(dd.x,dd.y))*0.12;                  // faint shading toward cell centres
    return mix(base-ctr, vec3(0.20,0.72,1.0), line);                    // cyan grid over the checker
  }`;

const VS2=`attribute vec2 p;attribute vec3 c;uniform vec4 fit;uniform vec3 vw;uniform vec2 vp;
  uniform vec2 res;varying vec3 vc;varying vec2 vuv;void main(){
  float sx=vw.x*(fit.x+fit.z*p.x)+vp.x; float sy=vw.x*(fit.y-fit.z*p.y)+vp.y;  // screen px
  gl_Position=vec4(2.0*sx/res.x-1.0, 1.0-2.0*sy/res.y, 0.0, 1.0); vc=c; vuv=p;}`;
const FS2=`precision mediump float;varying vec3 vc;varying vec2 vuv;uniform float alpha;uniform float chk;
  ${CHECKER_GLSL}
  void main(){
    if(chk>0.0) gl_FragColor=vec4(jouleChecker(vuv*chk), alpha);
    else gl_FragColor=vec4(vc,alpha);}`;

const VS3=`attribute vec3 p;attribute vec3 c;attribute float sh;attribute vec2 uv;
  uniform vec3 piv;uniform mat3 rot;uniform vec4 fit;uniform vec2 res;uniform vec2 vp;uniform float zk;
  varying vec3 vc;varying float vsh;varying vec2 vuv;void main(){
  vec3 q=rot*(p-piv);
  float sx=zk*(fit.y+fit.x*q.x)+vp.x, sy=zk*(fit.z-fit.x*q.y)+vp.y;   // pane-local device px
  gl_Position=vec4(2.0*sx/res.x-1.0, 1.0-2.0*sy/res.y, clamp(-q.z*fit.w,-0.99,0.99), 1.0);
  vc=c; vsh=sh; vuv=uv;}`;
const FS3=`precision mediump float;varying vec3 vc;varying float vsh;varying vec2 vuv;
  uniform float alpha;uniform float chk;uniform float chkTint;
  ${CHECKER_GLSL}
  void main(){
    vec3 base=vc;
    if(chk>0.0) base=mix(jouleChecker(vuv*chk), vc, chkTint);   // inset tints 14% energy color under the checker
    gl_FragColor=vec4(base*(0.30+0.70*vsh), alpha);}`;

function compile(gl,type,src){const s=gl.createShader(type);gl.shaderSource(s,src);gl.compileShader(s);
  if(!gl.getShaderParameter(s,gl.COMPILE_STATUS))console.error(gl.getShaderInfoLog(s));return s;}
function link(gl,vs,fs){const p=gl.createProgram();
  gl.attachShader(p,compile(gl,gl.VERTEX_SHADER,vs));gl.attachShader(p,compile(gl,gl.FRAGMENT_SHADER,fs));
  gl.linkProgram(p);
  if(!gl.getProgramParameter(p,gl.LINK_STATUS))console.error(gl.getProgramInfoLog(p));return p;}

const _ctxByCanvas=new WeakMap();
export function initGL(canvas){
  const hit=_ctxByCanvas.get(canvas); if(hit!==undefined)return hit;
  const glopts={antialias:true,premultipliedAlpha:false,alpha:true,preserveDrawingBuffer:true};
  const gl=canvas.getContext("webgl",glopts)||canvas.getContext("experimental-webgl",glopts);
  if(!gl){console.warn("WebGL unavailable -- mesh fills disabled");_ctxByCanvas.set(canvas,null);return null;}
  const prog=link(gl,VS2,FS2);
  const ctx={canvas,gl,prog2:prog,prog3:null,loc3:null,
    loc2:{p:gl.getAttribLocation(prog,"p"),c:gl.getAttribLocation(prog,"c"),
      fit:gl.getUniformLocation(prog,"fit"),vw:gl.getUniformLocation(prog,"vw"),
      vp:gl.getUniformLocation(prog,"vp"),res:gl.getUniformLocation(prog,"res"),
      alpha:gl.getUniformLocation(prog,"alpha"),chk:gl.getUniformLocation(prog,"chk")},
    posBuf:gl.createBuffer(),colBuf:gl.createBuffer(),wireBuf:gl.createBuffer(),
    verts:0,wireN:0,key:null,                        // VBO cache: rebuild only when frame/color config changes
    uint32Idx:!!gl.getExtension("OES_element_index_uint"),wireIdx:null,wireIdxN:0};   // static tri-edge index over the fill verts
  gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);
  _ctxByCanvas.set(canvas,ctx);return ctx;}

// The 3D program, lazily attached to an existing ctx.
export function initGL3(ctx){
  if(!ctx)return null; if(ctx.prog3)return ctx.prog3;
  const gl=ctx.gl,p=link(gl,VS3,FS3);
  ctx.prog3=p;
  ctx.loc3={p:gl.getAttribLocation(p,"p"),c:gl.getAttribLocation(p,"c"),sh:gl.getAttribLocation(p,"sh"),
    uv:gl.getAttribLocation(p,"uv"),
    piv:gl.getUniformLocation(p,"piv"),rot:gl.getUniformLocation(p,"rot"),
    fit:gl.getUniformLocation(p,"fit"),res:gl.getUniformLocation(p,"res"),
    vp:gl.getUniformLocation(p,"vp"),zk:gl.getUniformLocation(p,"zk"),
    alpha:gl.getUniformLocation(p,"alpha"),chk:gl.getUniformLocation(p,"chk"),
    chkTint:gl.getUniformLocation(p,"chkTint")};
  return p;}

export function resetProgramState2(ctx){const gl=ctx.gl;gl.useProgram(ctx.prog2);
  gl.uniform1f(ctx.loc2.chk,0);            // the checker belongs to fine mode
  gl.uniform1f(ctx.loc2.alpha,1.0);}
export function resetProgramState3(ctx){const gl=ctx.gl;if(!ctx.loc3)return;
  gl.disable(gl.DEPTH_TEST);
  gl.disableVertexAttribArray(ctx.loc3.sh);gl.disableVertexAttribArray(ctx.loc3.uv);}

export let _glPos=null,_glCol=null,_glWire=null;
function _grow(a,n){return (a&&a.length>=n)?a:new Float32Array(n);}
export function fillScratch(){return {pos:_glPos,col:_glCol,wire:_glWire};}

export function buildGLFills(F,rest,uv,fvox,resid,blendF,vpe,Kb,colorByLocal){
  const nT=F.length/3; _glPos=_grow(_glPos,nT*6); _glCol=_grow(_glCol,nT*9);
  const pos=_glPos,col=_glCol,rgb=[0,0,0];
  for(let i=0;i<nT;i++){const t=3*i,a=F[t],b=F[t+1],c=F[t+2];
    if(fvox)voxColorRGB(fvox[i],rgb,0);
    else if(resid)residRGB(resid,i,rgb,0);
    else if(blendF)errColorRGB(blendF.val[i],blendF.scale,rgb,0);
    else{const sd=sdTri([rest[3*a],rest[3*a+1],rest[3*a+2]],[rest[3*b],rest[3*b+1],rest[3*b+2]],
        [rest[3*c],rest[3*c+1],rest[3*c+2]],[uv[2*a],uv[2*a+1]],[uv[2*b],uv[2*b+1]],[uv[2*c],uv[2*c+1]]);
      triColorRGB(sd,colorByLocal==="sd"?null:(vpe?vpe[i]:null),Kb,rgb,0);}
    const po=6*i,co=9*i;
    pos[po]=uv[2*a];pos[po+1]=uv[2*a+1];pos[po+2]=uv[2*b];pos[po+3]=uv[2*b+1];pos[po+4]=uv[2*c];pos[po+5]=uv[2*c+1];
    for(let k=0;k<3;k++)for(let j=0;j<3;j++)col[co+3*k+j]=rgb[j];}
  return nT*3;}
// Expand faces to a LINES position buffer (3 edges/tri) for the faint wireframe. Returns the float count used.
export function buildGLWire(F,uv){const nT=F.length/3; _glWire=_grow(_glWire,nT*12); const out=_glWire;
  for(let i=0;i<nT;i++){const t=3*i,a=F[t],b=F[t+1],c=F[t+2],o=12*i;
    out[o]=uv[2*a];out[o+1]=uv[2*a+1];out[o+2]=uv[2*b];out[o+3]=uv[2*b+1];
    out[o+4]=uv[2*b];out[o+5]=uv[2*b+1];out[o+6]=uv[2*c];out[o+7]=uv[2*c+1];
    out[o+8]=uv[2*c];out[o+9]=uv[2*c+1];out[o+10]=uv[2*a];out[o+11]=uv[2*a+1];}
  return nT*12;}

export function uploadFills(ctx,nv,wn){const gl=ctx.gl;
  gl.bindBuffer(gl.ARRAY_BUFFER,ctx.posBuf);gl.bufferData(gl.ARRAY_BUFFER,_glPos.subarray(0,nv*2),gl.DYNAMIC_DRAW);
  gl.bindBuffer(gl.ARRAY_BUFFER,ctx.colBuf);gl.bufferData(gl.ARRAY_BUFFER,_glCol.subarray(0,nv*3),gl.DYNAMIC_DRAW);
  ctx.verts=nv;
  if(wn!=null){gl.bindBuffer(gl.ARRAY_BUFFER,ctx.wireBuf);gl.bufferData(gl.ARRAY_BUFFER,_glWire.subarray(0,wn),gl.DYNAMIC_DRAW);
    ctx.wireN=wn/2;ctx.wireIdxN=0;}}
// Wireframe over the fill verts themselves: a STATIC index list (a,b,b,c,c,a per tri) that only changes with nT,
// so a new frame costs no wire rebuild and no 12-float/tri reupload. Same segments as buildGLWire, pixel for pixel.
// Returns false (caller falls back to buildGLWire) when 32-bit indices are unavailable.
export function ensureWireIndex(ctx,nT){
  if(!ctx.uint32Idx)return false;
  if(ctx.wireIdxN!==nT){const gl=ctx.gl,idx=new Uint32Array(nT*6);
    for(let i=0,o=0,v=0;i<nT;i++,v+=3){idx[o++]=v;idx[o++]=v+1;idx[o++]=v+1;idx[o++]=v+2;idx[o++]=v+2;idx[o++]=v;}
    if(!ctx.wireIdx)ctx.wireIdx=gl.createBuffer();
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,ctx.wireIdx);gl.bufferData(gl.ELEMENT_ARRAY_BUFFER,idx,gl.STATIC_DRAW);
    ctx.wireIdxN=nT;}
  ctx.wireN=0;return true;}

export function drawFillsAndWire(ctx,opts){const gl=ctx.gl,L=ctx.loc2,o=opts||{};
  gl.uniform1f(L.alpha,o.fillAlpha==null?1.0:o.fillAlpha);
  gl.bindBuffer(gl.ARRAY_BUFFER,ctx.posBuf);gl.enableVertexAttribArray(L.p);
  gl.vertexAttribPointer(L.p,2,gl.FLOAT,false,0,0);
  gl.bindBuffer(gl.ARRAY_BUFFER,ctx.colBuf);gl.enableVertexAttribArray(L.c);
  gl.vertexAttribPointer(L.c,3,gl.FLOAT,false,0,0);
  gl.drawArrays(gl.TRIANGLES,0,ctx.verts);
  if(!ctx.wireN&&!ctx.wireIdxN)return;
  gl.disableVertexAttribArray(L.c);
  const w=o.wireRGB||[0.71,0.78,0.86];gl.vertexAttrib3f(L.c,w[0],w[1],w[2]);
  gl.uniform1f(L.alpha,o.wireAlpha==null?0.07:o.wireAlpha);
  if(ctx.wireIdxN){gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,ctx.wireIdx);   // positions: the fill buffer, still bound to L.p
    gl.drawElements(gl.LINES,ctx.wireIdxN*6,gl.UNSIGNED_INT,0);return;}
  gl.bindBuffer(gl.ARRAY_BUFFER,ctx.wireBuf);gl.enableVertexAttribArray(L.p);
  gl.vertexAttribPointer(L.p,2,gl.FLOAT,false,0,0);
  gl.drawArrays(gl.LINES,0,ctx.wireN);}

// Size the backing store to another canvas + clear to transparent.
export function resizeAndClear(ctx,w,h){const gl=ctx.gl;
  if(ctx.canvas.width!==w||ctx.canvas.height!==h){ctx.canvas.width=w;ctx.canvas.height=h;}
  gl.viewport(0,0,w,h);
  gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);}
