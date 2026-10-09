"use strict";

// 12 edges of a unit cube by corner index l = a*4 + b*2 + c
export const CUBE_EDGES=[[0,1],[2,3],[4,5],[6,7],[0,2],[1,3],[4,6],[5,7],[0,4],[1,5],[2,6],[3,7]];

export function boxCorners(o,size,p3,X,Y){
  const s=Array.isArray(size)?size:[size,size,size],out=[];
  for(let a=0;a<2;a++)for(let b=0;b<2;b++)for(let c=0;c<2;c++){
    const p=p3(o[0]+a*s[0],o[1]+b*s[1],o[2]+c*s[2]);out.push([X(p),Y(p)]);}
  return out;}
// Stroke a projected box's 12 edges as ONE path.
export function strokeBox(ctx,cor,col,k,w){
  ctx.strokeStyle=col;ctx.lineWidth=(w==null?1:w)/k;ctx.beginPath();
  for(const e of CUBE_EDGES){ctx.moveTo(cor[e[0]][0],cor[e[0]][1]);ctx.lineTo(cor[e[1]][0],cor[e[1]][1]);}
  ctx.stroke();}
// Fill + stroke a projected quad (4 screen points) -- cut-face planes, selection rectangles.
export function fillQuad(ctx,q,fill,stroke,k,w){
  ctx.beginPath();ctx.moveTo(q[0][0],q[0][1]);
  for(let i=1;i<q.length;i++)ctx.lineTo(q[i][0],q[i][1]);
  ctx.closePath();
  if(fill){ctx.fillStyle=fill;ctx.fill();}
  if(stroke){ctx.strokeStyle=stroke;ctx.lineWidth=(w==null?1:w)/k;ctx.stroke();}}

// arrow in the transformed 3D space (screen coords already); head size scales with 1/k.
export function drawArrow2D(ctx,x0,y0,x1,y1,k,col){ ctx.strokeStyle=col;ctx.lineWidth=1.1/k;
  ctx.beginPath();ctx.moveTo(x0,y0);ctx.lineTo(x1,y1);ctx.stroke();
  const dx=x1-x0,dy=y1-y0,L=Math.hypot(dx,dy)||1,ux=dx/L,uy=dy/L,h=4.5/k;
  ctx.beginPath();
  ctx.moveTo(x1,y1);ctx.lineTo(x1-h*(ux*0.87-uy*0.5),y1-h*(uy*0.87+ux*0.5));
  ctx.moveTo(x1,y1);ctx.lineTo(x1-h*(ux*0.87+uy*0.5),y1-h*(uy*0.87-ux*0.5));ctx.stroke(); }

// filled dot / hollow reticle at a screen point, sized in constant screen px
export function marker(ctx,x,y,r,col,k){ctx.fillStyle=col;ctx.beginPath();ctx.arc(x,y,r/k,0,6.29);ctx.fill();}
export function reticle(ctx,x,y,r,col,k,w){ctx.strokeStyle=col;ctx.lineWidth=(w==null?1.2:w)/k;
  ctx.beginPath();ctx.arc(x,y,r/k,0,6.29);ctx.stroke();}
// crosshair reticle: circle plus four ticks, for the health diagnostics overlays
export function crosshair(ctx,x,y,r,col,k,w){const R=r/k,g=R*0.45;
  ctx.strokeStyle=col;ctx.lineWidth=(w==null?1.2:w)/k;
  ctx.beginPath();ctx.arc(x,y,R,0,6.29);
  ctx.moveTo(x-R-g,y);ctx.lineTo(x-R,y); ctx.moveTo(x+R,y);ctx.lineTo(x+R+g,y);
  ctx.moveTo(x,y-R-g);ctx.lineTo(x,y-R); ctx.moveTo(x,y+R);ctx.lineTo(x,y+R+g);
  ctx.stroke();}

// 3-axis translate gizmo at world Q (drawn in the transformed 3D space). Axis length L world units.
export function drawGizmo(ctx,Q,p3,X,Y,k,L){ const qs=p3(Q[0],Q[1],Q[2]),col=["#e5484d","#46c46a","#4c8ff0"];
  ctx.fillStyle="#f5f7fa";ctx.beginPath();ctx.arc(X(qs),Y(qs),3.2/k,0,6.29);ctx.fill();
  for(let ax=0;ax<3;ax++){const e=[0,0,0];e[ax]=1;const es=p3(Q[0]+L*e[0],Q[1]+L*e[1],Q[2]+L*e[2]);
    ctx.strokeStyle=col[ax];ctx.lineWidth=2.2/k;ctx.beginPath();ctx.moveTo(X(qs),Y(qs));ctx.lineTo(X(es),Y(es));ctx.stroke();
    ctx.fillStyle=col[ax];ctx.beginPath();ctx.arc(X(es),Y(es),3.4/k,0,6.29);ctx.fill();} }

// Stroke width for the MASS line layers (wire, ghosts, lattice, 1-complex): the requested CSS width, capped at
// one device pixel. Skia rasters a stroke as a hairline only when it is <= 1 device px; above that the full
// stroker runs, and at dpr 2 (the embedded CEF viewer) a 0.6 css px wire is 1.2 device px -> ~360 ms per
// redraw for 200k segments vs ~60 ms as a hairline. At dpr 1 this returns w/k unchanged.
export function hairline(w,k,dpr){return Math.min(w,1/(dpr||1))/k;}

// short status text in a dark plate, top-left of a pane (the candidate/reason banner)
export function plateText(ctx,text,x,y,col){
  ctx.font="12px monospace";const tw=ctx.measureText(text).width;
  ctx.fillStyle="rgba(20,24,30,.82)";ctx.fillRect(x,y,tw+18,24);
  ctx.fillStyle=col||"#ffb86b";ctx.fillText(text,x+9,y+16);}

// centred label -- what an unported mode paints instead of a view
export function centerLabel(ctx,text,w,h,col){
  ctx.save();ctx.font="12px ui-monospace,Menlo,Consolas,monospace";ctx.textAlign="center";
  ctx.fillStyle=col||"#3a4452";ctx.fillText(text,w/2,h/2);ctx.restore();}
