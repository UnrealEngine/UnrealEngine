"use strict";
// Inspecting a candidate: its geometry lives behind the blob key and is replayed into the store under the step's
// scope (replayed blob events carry no scope tag, origin.scope attributes them), its frames are fetched before it
// is shown, then the cursor moves onto it. DOM-free; the caller repaints when the promise settles.
import {applyEvent} from "./store.js";
import {curFrames} from "./session.js";
import {laneIndexOf} from "./lanes.js";
import {fetchBlob} from "../stream/source.js";
import {ensure, request} from "../stream/payload.js";

export async function enterCandidate(store, session, si, ci) {
  const st = store.steps[si], c = st && st.cands[ci];
  if(c && c.geom && !c.fetched) {
    c.fetched = true;
    try {
      const evs = await fetchBlob(c.blob);
      const origin = {kind: "blob", scope: st.scope != null ? st.scope : store.curScope};
      // The probe's own field and samples arrive here too; they are fetched on arrival like the stream's
      if(Array.isArray(evs)) for(const ev of evs) {
        try { const eager = applyEvent(store, ev, origin); if(eager) request(eager.rec, eager.kind); }
        catch(e) { console.error("cand replay ev failed", ev && ev.t, e); }
      }
    } catch(err) { c.fetched = false; console.error("candidate fetch failed", err); }
  }
  if(c && c.iters && c.iters.length) for(const fr of c.iters) await ensure(fr, "frame");
  if(st) { const L = store.lanes[laneIndexOf(store, st.scope)]; if(L && L.scope !== session.focusScope) session.focusScope = L.scope; }
  session.inspect = {step: si, cand: ci}; session.playing = false;
  session.playhead = Math.max(0, curFrames(store, session).length - 1);
}
