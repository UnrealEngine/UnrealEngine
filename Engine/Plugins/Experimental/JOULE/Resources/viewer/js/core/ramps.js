"use strict";

export const settings={autoScale:false, errThresh:0.5, uvgradThr:1.25};

export const RAMP=[[.19,.19,.63],[.16,.74,.92],[.64,.99,.23],[.98,.5,.13],[.48,.02,.01]];
export function turbo(t){if(!Number.isFinite(t))return "rgb(110,116,124)";
  t=t<0?0:t>1?1:t;const x=t*(RAMP.length-1),i=Math.floor(x),f=x-i,
  a=RAMP[i],b=RAMP[Math.min(i+1,RAMP.length-1)];
  return `rgb(${255*(a[0]+f*(b[0]-a[0]))|0},${255*(a[1]+f*(b[1]-a[1]))|0},${255*(a[2]+f*(b[2]-a[2]))|0})`;}
export function turboRGB(t,out,o){if(!Number.isFinite(t)){out[o]=.43;out[o+1]=.45;out[o+2]=.49;return;}
  t=t<0?0:t>1?1:t;const x=t*(RAMP.length-1),i=Math.floor(x),f=x-i,
  a=RAMP[i],b=RAMP[Math.min(i+1,RAMP.length-1)];
  out[o]=a[0]+f*(b[0]-a[0]);out[o+1]=a[1]+f*(b[1]-a[1]);out[o+2]=a[2]+f*(b[2]-a[2]);}

export function errColor(v,scale98){
  if(v<0) return "#000";                               // flipped/degenerate sentinel
  const denom = settings.autoScale ? Math.max(scale98,1e-12) : Math.max(settings.errThresh,1e-9);
  return turbo(Math.min(1.0, Math.sqrt(Math.max(0,v)/denom)));   // sqrt = perceptual spread
}
export function errColorRGB(v,scale98,out,o){
  if(v<0){out[o]=out[o+1]=out[o+2]=0;return;}
  const denom=settings.autoScale?Math.max(scale98,1e-12):Math.max(settings.errThresh,1e-9);
  turboRGB(Math.min(1.0,Math.sqrt(Math.max(0,v)/denom)),out,o);}

// deterministic hash -> [0,1) (stable pseudo-random for jitter/random scatter, so sample identity persists across frames)
export function hash01(n){ let h=(n^0x9e3779b9)>>>0; h=Math.imul(h^(h>>>16),0x85ebca6b)>>>0; h=Math.imul(h^(h>>>13),0xc2b2ae35)>>>0; h^=h>>>16; return (h>>>0)/4294967296; }

// distinct categorical color per voxel id (golden-angle hue hash, so neighbors separate well)
export function voxColor(id){return `hsl(${(id*137.508)%360},58%,56%)`;}
export function voxColorRGB(id,out,o){const h=((id*137.508)%360)/360,s=.58,l=.56;   // hsl -> rgb
  const q=l<.5?l*(1+s):l+s-l*s,p=2*l-q,hk=h;
  const tc=[hk+1/3,hk,hk-1/3];for(let k=0;k<3;k++){let t=tc[k];if(t<0)t+=1;if(t>1)t-=1;
    out[o+k]=t<1/6?p+(q-p)*6*t:t<1/2?q:t<2/3?p+(q-p)*(2/3-t)*6:p;}}

// island/chart colors
export const PAL=['#7cc7ff','#ff9f40','#66c266','#e05a5a','#b48ead','#4bc0c0','#c9a227','#e78ac3'];
export function hexA(h,a){const n=parseInt(h.slice(1),16);return "rgba("+((n>>16)&255)+","+((n>>8)&255)+","+(n&255)+","+a+")";}
export function chartCol(c,a){return c===0?("rgba(150,163,180,"+a+")"):hexA(PAL[(c-1)%PAL.length],a);}
export function chartRGB(c){if(c===0)return [150,163,180];const n=parseInt(PAL[(c-1)%PAL.length].slice(1),16);return [(n>>16)&255,(n>>8)&255,n&255];}

// per-method colors of the projection menu (identity/planar/sdf/skeleton/curvfit)
export const PM_NP=[0,4,0,9,18];                            // fixed per-method float count (sdf is VARIABLE: cx*cy*cz+3)
export const PM_NAME=["identity","planar","sdf","skeleton","curvfit"];
export const PM_COL=["#8a8f98","#5aa5e0","#e0a63c","#3ce0a6","#c060e0"];

// diverging SDF color: white at phi=0, blue inside (phi<0), orange outside (phi>0); saturates by +-2 voxel.
export function sdfColor(phi,vw){const t=Math.max(-1,Math.min(1,phi/(2*vw))),a=Math.abs(t),c=t<0?[80,150,240]:[240,150,70];
  return `rgb(${Math.round(255+(c[0]-255)*a)},${Math.round(255+(c[1]-255)*a)},${Math.round(255+(c[2]-255)*a)})`;}
