"use strict";
import {createStore, applyEvent, isStructural} from "./model/store.js";
import {createSession, curFrames} from "./model/session.js";
import {connect, stream, fetchBin} from "./stream/source.js";
import {configure as configurePayloads, request as requestPayload} from "./stream/payload.js";
import {createShell} from "./components/shell.js";
import {createTimeline} from "./components/timeline.js";
import {createTransport} from "./components/transport.js";
import {createLanesStrip} from "./components/lanes.js";
import {createInset} from "./components/inset.js";

import {mode as fieldMode} from "./modes/field.js";
import {mode as genusMode} from "./modes/genus.js";
import {mode as solveMode} from "./modes/solve.js";
import {mode as xferMode} from "./modes/backtransfer.js";
import {mode as projectMode} from "./modes/projection.js";

// The page's capture: one store, one cursor over it, one shell owning the chrome. Everything else gets them by parameter.
const store=createStore(), session=createSession(store);
const ctx={store,session,stream};           // ONE context object: the shell hands this same object to every mode's init
const shell=ctx.shell=createShell(ctx);
ctx.timeline=createTimeline(ctx);
ctx.transport=createTransport(ctx);
ctx.lanesStrip=createLanesStrip(ctx);
ctx.inset=createInset(ctx);
shell.setLanesVisible(ctx.lanesStrip.lanesVisible);

// ---------- stream intake ----------
// Payloads the event announced are fetched on arrival; a landing repaints, a frame only when it is the one on screen
configurePayloads({fetchBin, onLanded(rec,kind){ if(kind!=="frame"||curFrames(store,session)[session.playhead]===rec)shell.notifyChange(false); }});
function onEvent(e){
  const eager=applyEvent(store,e,{kind:"stream"});
  if(eager)requestPayload(eager.rec,eager.kind);
  if(isStructural(e))shell.dirty();
}

// ---------- boot ----------
for(const m of [fieldMode,genusMode,solveMode,xferMode,projectMode])shell.registerMode(m);   // registration order = rail order
shell.buildRail();
shell.wire();
shell.applyChrome();
connect({onEvent, onMessage:shell.schedule, onStatus:shell.schedule});
shell.render();
window.joule={store,session,shell};   // the page's handle for scripts and the devtools console
