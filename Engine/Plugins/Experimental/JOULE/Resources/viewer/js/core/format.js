"use strict";
// Readout formatting shared by the timeline, the transport and the mode panels (two copies of each lived in the modes)
export function fmt(x){return x==null?"—":(+x).toFixed(4);}
export function fmtB(b){return b<1024?b+" B":b<1048576?(b/1024).toFixed(1)+" KiB":(b/1048576).toFixed(2)+" MiB";}
