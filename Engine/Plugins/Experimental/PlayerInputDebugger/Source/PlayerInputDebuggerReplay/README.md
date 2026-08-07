# Input Replay (PlayerInputDebuggerReplay)

Records **every platform input event** reaching the application - keyboard, mouse,
gamepad, touch, gestures, motion (the full `FGenericApplicationMessageHandler`
surface) - into a timestamped JSON-Lines file, and plays such files back with
wall-clock scheduling. Playback is tick-rate agnostic: a capture from a 240Hz
machine replays the identical event sequence on a 30Hz client. Works in the
editor, cooked clients (non-Shipping), and UEFN.

## Quick start

Record (QA / repro author):

```
Input.Replay.Record.Start            ; timestamped file in Saved/InputRecordings/
...reproduce the bug...
Input.Replay.Record.Stop
```

The file streams and flushes continuously, so **if the client crashes, the
recording up to the crash survives** - grab it and attach it to the bug.
`Input.Replay.OpenFolder` opens the recordings folder in the OS file browser
(desktop platforms) to make the files easy to find.

Recordings are written to `<ProjectPersistentDownloadDir>/InputRecordings/` -
the engine's guaranteed-writable-at-runtime location, which resolves under
Saved on desktop/editor and to the platform's persistent storage on consoles.
If that location is not writable on a particular console/title, set
`Input.Replay.Directory` to a writable path; the failure message names the
directory and whether the folder or the file could not be created.

**Or write on the desktop tool instead (Unreal-Insights model).** The tab's
"Write recording on this machine" checkbox (on by default) makes the target
keep NO file: it streams events over the bus to the connected tool, which
writes the `.jsonl` on its own disk. This is the robust path for console
devkits - no writable target disk needed. The target-authored header is
streamed verbatim so the file is byte-identical to a target-written one.
Reliability is gap-detection like Insights (no retransmit): a dropped per-frame
batch is flagged "INCOMPLETE: N batch(es) lost", which is rare at input's tiny
data rate.

Play back (engineer):

```
Input.Replay.Play MyCapture.jsonl    ; bare names resolve to Saved/InputRecordings/
Input.Replay.Stop                    ; abort early; releases held keys/buttons
Input.Replay.Status
```

Options (set before Play): `Input.Replay.TimeScale`, `Input.Replay.Loop`,
`Input.Replay.RemapToPrimaryUser` (default on: recorded gamepad user/device ids
land on local player 0), `Input.Replay.ConsumeRealInputDuringPlayback`
(swallow your own mouse/keyboard while the repro plays; input-thread-off only).

`Input.Replay.StartDelay` defers the actual start of a recording or playback by
N seconds so you can set the game up first - a countdown progress bar shows in
the game viewport while it waits (stop commands cancel a pending start).
`Input.Replay.Record.Duration` auto-stops recordings after N seconds so nobody
has to remember to stop them; while such a recording runs, a "stops in Ns"
countdown bar shows in the viewport and the tab. Both values can also be passed
per invocation (handy on cooked builds):

```
Input.Replay.Record.Start MyCapture Delay=5 Duration=30
Input.Replay.Play MyCapture Delay=10
```

UI: the **PlayerInputDebugger panel has a Record/Playback tab** (editor Window
menu, or the standalone PlayerInputDebugger program) - works against the local
session or a remote cooked/UEFN client over MessageBus (launch the client with
`-Messaging`). File paths in the tab resolve on the *target* machine's disk;
the `...` button next to the playback file browses this machine's
Saved/InputRecordings, and `Open Replay Folder` (below the feed) opens it in
the OS file browser. Recording is one record/stop transport button (with an
optional auto-stop duration); playback uses play/stop transport buttons. The
`Start Delay` spinner defers either start with a countdown bar in the tab and
on the target's screen. The tab's **Live Event Feed** section streams every
recorded (`[REC]`) and played-back (`[PLAY]`) event while a session runs
(batched per frame, capped with a visible drop count).

Per-event diagnostics also go to the log at Verbose:
`Log LogInputReplay Verbose` prints one `Recorded {...}` / `Played {...}` line
per event in the file's own JSON schema.

## How it records (input-thread aware)

- `input.UseInputThread 1`: two `FAsyncInputConsumer`s registered on
  `FGenericPlatformInputPump` (Platform + Game channels, analog coalescing off)
  receive every event with producer-side timestamps. No handler-chain changes.
- `input.UseInputThread 0`: a pass-through wrapper around the installed message
  handler stamps the same records at call time.

The recorder re-arms automatically if the CVar is toggled mid-recording.

Playback dispatches into the *current* top-level message handler under the
recorded producer channel, so with the input thread on it takes the same
queue/drain/guard path as real device input, and with it off it dispatches
synchronously like a real device. Both modes support record-during-playback,
which is the fidelity self-check ("echo test",
`PlayerInputDebugger.InputReplay.EchoRoundTrip`).

## File format

Line 1: header `{"Header":1,"Build":...,"Platform":...,"InputThread":...}`.
Every other line: one event, e.g.

```
{"T":1.2345678,"Ch":"G","E":"ControllerButton","Key":"Gamepad_FaceButton_Bottom","Pressed":true,"Repeat":false,"User":0,"Dev":0}
```

`T` = seconds since recording start (wall clock, producer-side). `Ch` = P
(platform lane: KBM/touch) or G (game lane: gamepad, guarded by modal/focus
rules on playback). A truncated final line (crash capture) parses as clean EOF.

## Known limitations (v1)

- `ConsumeRealInputDuringPlayback` is unsupported while the input thread runs
  (consumers cannot swallow events); real input mixes in, with a warning.
- XR/motion-controller (`IMotionController`) and IME text composition bypass the
  message-handler path and are not captured.
- Remote playback of a LOCAL file: in the tab, use the folder button to pick a
  file on your machine and press Play - it is streamed to the connected instance
  and played from memory (no write to the target's disk, so it works on a
  console devkit whose disk is read-only). Files above ~12 MB are refused; copy
  those to the target and play by path. Recordings made ON the target's own disk
  are still fetched from there yourself.
- Input playback reproduces *inputs*, not world state: gameplay repros still
  need the same build/map/seed; input-layer bugs (Enhanced Input, Slate routing,
  focus, chords, device pairing) replay exactly.
- Absolute mouse positions are desktop-space; a different window layout or
  resolution can shift click targets (raw-delta mouse, i.e. in-game captured
  cursor, is unaffected). Header records the display size for diagnosis.
