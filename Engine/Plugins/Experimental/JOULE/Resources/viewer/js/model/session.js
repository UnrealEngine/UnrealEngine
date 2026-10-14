"use strict";
// The user's cursor over a store: which lane is in focus, each lane's playhead, the inspected step/candidate,
// playback, the big-view card. frames/playhead resolve to the FOCUSED lane, so the stage, ribbon, inset and
// transport read one timeline. The follow-live rule and the first-job-lane focus are cursor policy reacting to
// data, so they attach to the store as listeners when the session is created. Every operation takes the store:
// nothing here is a page singleton.
import {onStore} from "./store.js";

export function createSession(store) {
  const session = {
    focusScope: 0,        // the lane in focus, by its scope id (stable across a lane re-sort)
    playheads: {0: 0},    // per lane scope
    inspect: null,        // {step, cand} when inspecting a step/candidate, else null
    playing: false, speed: 1,
    bigView: null         // {kind: "hoist", scope} | {kind: "atlas"}: the log's full-canvas cards
  };
  Object.defineProperty(session, "frames", {get() { return focusedLane(store, session).frames; }, enumerable: true});
  Object.defineProperty(session, "playhead", {
    get() { return session.playheads[focusedLane(store, session).scope] || 0; },
    set(v) { session.playheads[focusedLane(store, session).scope] = v; },
    enumerable: true
  });

  // Follow live, per lane: a playhead at the tail stays at the tail while nothing is being inspected or played
  onStore(store, "frame", L => {
    const ph = session.playheads[L.scope] || 0;
    if(!session.inspect && !session.playing && ph >= L.frames.length - 2) session.playheads[L.scope] = L.frames.length - 1;
  });

  // First job lane: leave the empty pipeline lane for it
  onStore(store, "lane", L => {
    const F = focusedLane(store, session);
    if(!L.pipeline && F && F.pipeline && !F.frames.length) session.focusScope = L.scope;
  });
  return session;
}

export function focusedLane(store, session) { return store.lanes.find(l => l.scope === session.focusScope) || store.lanes[0]; }
export function focusLaneIndex(store, session) { return Math.max(0, store.lanes.indexOf(focusedLane(store, session))); }

export function setFocusLane(store, session, idx) {
  const L = store.lanes[idx];
  if(!L || L.scope === session.focusScope) return;
  session.focusScope = L.scope; session.inspect = null; session.bigView = null; session.playing = false;
  if(session.playhead >= L.frames.length) session.playhead = Math.max(0, L.frames.length - 1);
}

// The active scrub track: an inspected candidate's probe iters, else the focused lane
export function curFrames(store, session) {
  if(session.inspect && session.inspect.cand != null) {
    const st = store.steps[session.inspect.step]; const c = st && st.cands[session.inspect.cand];
    return c && c.iters ? c.iters : [];
  }
  return session.frames;
}

// The field snapshot in force at lane-timeline frame i: the solver re-emits one only when the lattice changes
// (refine), right before the first frame solved on it, so it is the last snapshot with frame <= i.
export function fieldAt(store, tid, i) {
  const H = tid != null ? store.fieldHist[tid] : null;
  if(!H || !H.length) return tid != null ? (store.field[tid] || null) : null;
  let k = H.length - 1; while(k > 0 && H[k].frame > i) k--;
  return H[k];
}

// The snapshot behind the frame on screen. A candidate's probe track is replayed after the fact, so its snapshots
// carry no usable frame index; it keeps the latest one for its own topology.
export function curField(store, session, tid) {
  if(tid == null) return null;
  if(session.inspect && session.inspect.cand != null) return store.field[tid] || null;
  return fieldAt(store, tid, session.playhead);
}
