---
name: diagnose-dangling-material-ub
description: >-
  Diagnoses crashes caused by rendering with a freed (dangling) material uniform buffer in Unreal Engine: access violations while
  binding or validating a uniform buffer (for example in the Nanite base pass or when drawing cached mesh draw commands), stale
  MaterialUB / serial number errors from r.Nanite.Debug.ValidateShadingBinUB, or "a consumer still holds a released material uniform
  buffer". Works from an Unreal Insights trace captured with the RenderTrace MaterialCache channel and the stale buffer's address.
  Also answers "what do I need to capture to debug this".
compatibility: >-
  Needs Python 3 (standard library only) and UnrealInsights built from an engine that contains the RenderTraceInsights plugin with the
  RenderTrace.ExportMaterialCacheTrace command. The traced build must be a non-shipping build with the MaterialCache render tracing.
---

# Diagnosing dangling material uniform buffers

A material render proxy (`FMaterialRenderProxy`) caches its uniform expressions in a uniform buffer. Rendering systems copy the raw
buffer pointer (plus the proxy's serial number at that time) when they cache work for a primitive, without keeping the buffer alive.
When the proxy is invalidated, it drops its reference, the buffer is destroyed, and every cached copy of the pointer must have been
replaced before the next frame renders. A crash on a freed material uniform buffer means some consumer kept the old pointer. The job
is to find which consumer, and why it wasn't refreshed.

Your deliverable is an evidence-backed explanation, not a fix. Keep observed facts (with database IDs) separate from inferences.

## What the user must provide

When asked "what do I need to debug this", answer with this list.

1. **A trace (`.utrace`) that runs until the crash**, captured from a non-shipping build with these trace channels:
   `callstack`, `module`, `rendertrace`, and the render tracing sub-channel `MaterialCache`. For example:
   ```
   UnrealEditor.exe <project> -trace=default,callstack,module,rendertrace -rendertracechannels=MaterialCache -tracefile=<path>.utrace
   ```
   - `-rendertracechannels` selects the render tracing sub-channels. It overrides the read-only cvar `r.Trace.Channels`, whose
     default (`Submission`) does not include `MaterialCache`. Other sub-channels can be added with commas, e.g.
     `Submission,MaterialCache`.
   - `-tracefile` streams the trace to disk, so it survives the crash. The trace is expected to end at the crash.
   - `callstack` and `module` are needed for resolved callstacks. The symbols (PDBs) of the traced binaries must be available on the
     machine that runs the analysis; for local builds they are found automatically.
2. **The address of the stale uniform buffer.** Any source works:
   - the access violation or validation message in the crash log or callstack,
   - a debugger (the `FRHIUniformBuffer*` being bound or validated),
   - the error logged by `r.Nanite.Debug.ValidateShadingBinUB` (see below).
3. Optionally, the crash log, which helps relate the crash callstack to what the trace shows.

### Optional: r.Nanite.Debug.ValidateShadingBinUB

Setting `r.Nanite.Debug.ValidateShadingBinUB=1` in the repro run makes the Nanite base pass check, before dispatching, that every
shading pipeline's cached `MaterialUB` pointer still matches its material proxy's current buffer. On a mismatch it logs an error
(`Stale uniform buffer found for material ...: CachedUB=<address> (serial N), CurrentUB=<address> (serial M)`, with the bin ID, its
reference count and the primitives that own the bin) and then asserts. The serial numbers are printed but not compared: invalidations
which don't recreate the buffer (e.g. material instance parameter changes) bump the serial and update the same buffer in place. This catches the problem deterministically at the first
stale dispatch instead of relying on a lucky access violation, and `CachedUB` is the address to diagnose. It only covers Nanite base
pass shading pipelines, so don't expect it in every report, and suggest it when a repro run is possible and the user doesn't have
a clean address.

### The editor's stale Nanite bin safety net: r.Nanite.MaterialBins.RefreshStaleMaterialUB

In the editor, this cvar (on by default) makes every scene update after a material buffer release scan the Nanite shading pipelines
for a `MaterialUB` pointer that no longer matches the proxy's current buffer, and rebuild the Nanite bins of the primitives holding
one. With it on, the Nanite base pass usually doesn't crash and the validator doesn't fire: the bug is still there, but the safety net
hides it. It doesn't cover cached mesh draw commands, and it doesn't fix the cause (the primitive's missing refresh).
- To reproduce a crash or a validation error, run with `r.Nanite.MaterialBins.RefreshStaleMaterialUB=0`.
- With it on, the trace records the rescues (see Step 4): each rescued consumer is a detected instance of the bug, and its stale
  buffer can be triaged like a crash address. `v_stale_bins` lists the stale bins found (with the stale buffer's address).

## Step 1: build UnrealInsights if needed

From the engine root:
```
Engine\Build\BatchFiles\Build.bat UnrealInsights Win64 Development -WaitMutex     (Windows)
Engine/Build/BatchFiles/Linux/Build.sh UnrealInsights Linux Development          (Linux)
Engine/Build/BatchFiles/Mac/Build.sh UnrealInsights Mac Development              (Mac)
```
The RenderTraceInsights plugin is enabled by default and depends on the SQLiteCore plugin. If the export command below isn't
recognized (the log shows no `RenderTrace.ExportMaterialCacheTrace:` lines), the binary doesn't contain the plugin or is out of
date: rebuild it.

## Step 2: export the trace to SQLite

1. Write a response file (the command-line option strips quotes, so paths go in a file). One command per line:
   ```
   RenderTrace.ExportMaterialCacheTrace <output>.db -Quit
   ```
   Optional `-Timeout=<seconds>` limits how long it waits for analysis and symbols (default 1800). When it expires, the export runs
   anyway; if analysis wasn't complete, `meta.analysis_complete` is 0 and the database is missing the rest of the trace.
2. Run UnrealInsights headless:
   ```
   Engine/Binaries/Win64/UnrealInsights.exe -OpenTraceFile="<trace>.utrace" -NoUI -ExecOnAnalysisCompleteCmd="@=<file>.rsp" -ABSLOG="<log>.log" -log
   ```
   - Do **not** add `-AutoQuit`: it exits when analysis completes, before symbols are resolved and before the export runs. `-Quit`
     in the response file exits after the export.
   - The command waits until analysis is complete and callstack symbols are resolved, then writes the database, replacing any
     existing file. Expect tens of seconds for a few minutes of trace; the database can be hundreds of MB.
3. Check the log for `RenderTrace.ExportMaterialCacheTrace: wrote "<db>"` (or an error line) and the symbol statistics. With `-Quit`, a
   failed export also exits with code 1.

## Step 3: orient yourself in the database

Scripts are in `scripts/` next to this file. They only read the database.

```
python scripts/query.py <db> --schema          # meta table (read meta.notes!), tables, views, columns, row counts
python scripts/query.py <db> "<sql>"           # ad-hoc query, output capped (--limit, --width)
python scripts/query.py <db> --file <query.sql>
```

Check `meta.schema_version` (the scripts support 5), `meta.symbols_resolved` and `meta.analysis_complete` (0 means the trace was only
partially analyzed: re-export with a longer `-Timeout`, and don't classify holders from it). If the tables that hold uniform buffer events are
empty, the trace wasn't captured with the `MaterialCache` sub-channel: ask for a new capture.

Key conventions (also in `meta.notes`):
- Uniform buffers, material proxies and primitive scene infos are identified by address, and **addresses are reused**, so each object
  has one row per lifetime. Join on the `*_id` columns, never on addresses across time.
- `primitive_scene_infos` has one row per scene membership interval (added → removed). `primitive_component_id` (the PrimitiveId)
  identifies the component across proxy recreation; `scene_proxy_address` changes when the proxy is recreated.
- `create_observed`/`add_observed = 0`: the object existed before tracing started; the time is the first time it was seen.
  `destroy_observed = 0` with a `destroy_time`: the destruction wasn't traced and was inferred when a new object appeared at the same
  address; `destroy_time` is that later creation, an upper bound on the real destruction.
- NULL means not applicable or not traced, never zero.
- `meta.trace_duration` is not the crash time: the trace can keep recording long after the crash (for example while the crash
  handler runs). The end of engine activity (last scene and consumer events, reported by `triage.py`) is the best estimate of when
  the process stopped rendering.
- Names are in `strings`, referenced by `*_name_id`. Callstacks are in `callstack_frames` / `symbols` / `modules` (`v_callstacks`).
- `v_*` views join names in and show addresses as 16-digit uppercase hex, the format used by engine logs.

## Step 4: run the triage

```
python scripts/triage.py <db> <address>          # e.g. 000001A2B3C4D5E0 or 0x000001A2B3C4D5E0
python scripts/triage.py <db> <address> --json   # full report, every holder, for further processing
python scripts/triage.py <db> <address> --buffer-id <id>   # a specific buffer instance at the address
```

It analyzes the **latest** buffer instance at the address (traces end at the crash, so that's the one in use), or the one given with
`--buffer-id` (for a buffer that isn't the last one at its address, e.g. a stale buffer the safety net found earlier in the trace), and
prints:
- all buffer instances at the address,
- the owner proxy, the assignment (serial number), the release (which event, which material update, invalidation callstack) and the
  replacement buffer,
- the material update that released it: its kind (see Background), materials, begin callstack, and depending on the kind the dirtied
  components, the recached instances (and whether one of them owns the buffer's proxy), the scene updates (teardown / rebuild) or the
  static mesh selection,
- the end of engine activity (last consumer registration/release, scene add/remove, material event) and the time from the buffer's
  destruction to it,
- consumer counts: released before the buffer was released, between release and destruction, after destruction, never released,
- holders grouped by rule, kind, owner name, resource, scene, dirtied component name and bin,
- the refresh after the release. For shader compilation updates, the scene update that released the buffer's other consumers (its
  peers): when they were released, how many scene infos were removed until the first addition, and what happened from the first
  addition to the end of the trace. For update contexts, the context's own refresh points: when the teardown and rebuild scene updates
  executed, or when the static mesh rebuild removed the selected registrations, and how many of the buffer's consumers were released
  by them,
- the scene activity of the holders' owners after the release: scene infos removed (and how many of those were added again), added,
  and still in the scene at the end,
- a sweep of every consumer, for any buffer, still holding a destroyed buffer at the end of the trace, grouped by owner and by
  releasing update (`--no-sweep` skips it). The analyzed address is often just the first one hit; the sweep shows the full extent,
- what the stale Nanite bin safety net did during the trace: scans, stale bins found (and how many had no primitive holding them,
  i.e. leaked registrations), primitives marked, consumers released by its rebuild,
- **holders**: consumers that never released the buffer before the end of the trace, or were released only by the safety net's
  rebuild (marked "rescued"; they would have kept the buffer without it), each with its scene info interval, whether the
  releasing update dirtied it, selected it for the static mesh rebuild, or found it in the scene at its teardown, which updates dirtied
  it, the next scene info with the same PrimitiveId and what that one captured, and a classification rule.

If an address has no traced buffer, or the buffer has no holders, that is a finding too (see Limits).

Without a crash address, if the safety net was on, start from its rescues: `SELECT stale_uniform_buffer_address_hex,
stale_uniform_buffer_id, proxy_name, num_marked_primitives, time FROM v_stale_bins` lists every stale buffer it found. Triage each one
with `--buffer-id <stale_uniform_buffer_id>`: addresses are reused, and the latest instance at the address is often an unrelated, live
buffer. Rescued holders are classified with the same rules as never-released ones; a removal of the holder's primitive after the
rescue is ignored, since without the safety net that removal is what would have released it.

Only consumers of the scan's stale buffers count as rescued. The rebuild also releases the marked primitives' other, up to date bins,
and the scan matches stale bin IDs across mesh passes, so it can mark primitives that never held a stale buffer (marks without a proxy
or buffer in `v_stale_bin_marks`); neither is evidence of the bug.

### Was the holder's release skipped, or still in flight?

How to check this depends on the kind of the releasing update (`update.kind` in the triage output).

**Shader compilation update.** It's normal for consumers to release a buffer shortly after it's destroyed: the scene update that
removes the old primitives runs after the invalidation. That is only harmful if a frame renders in between, and the trace can end
during that window. So before concluding that a holder was skipped, check that the scene update which released its peers had
**finished its removal phase**. A scene update removes primitives first and adds the new ones after, so the first scene addition
after the peer releases marks the end of the removals:
- If additions and registrations follow and the holder was not removed before them, the holder wasn't part of that scene update:
  its release wasn't pending, it was skipped.
- If activity ends before any addition follows the peer releases, the removal phase may have been cut off; the holder's release may
  have been in flight. Say so and don't classify it as skipped with high confidence.

State the result of this check in the report, with the numbers from the triage output.

**Update context that recreates render states.** The context tears the render states down, waits for the render thread, and only
then releases the buffers. A holder that was in the scene when the teardown executed and was never removed was skipped; there is no
window in which its release could have been pending.

**Update context that rebuilds static draw lists.** The selected primitives are marked right after the releases
(`static_meshes_queued_time`), and their registrations are removed by the next scene update. If engine activity ends before a scene
update follows that time, the removal may have been in flight.

If a validation error from `r.Nanite.Debug.ValidateShadingBinUB` is available, it settles this too: it runs before dispatch, after
that frame's scene update, so the bins it reports survived a completed scene update.

## Step 5: interpret the rules and verify them

The rules are mechanical. For each, confirm the key facts yourself with `query.py`, then reason about the cause.

| Rule | What the data shows | What it suggests | Verify next |
|---|---|---|---|
| `not-dirtied` | Shader compilation update only. The releasing update exists, but its dirtied components don't include this primitive (PrimitiveId + scene proxy), and the primitive stayed in the scene. | The update never asked this primitive to recreate its render state: the association between the updated materials and this primitive was missed. | Does the primitive use the released proxy's material (compare the update's materials with the proxy name, and the component's used materials in other updates)? Was the same PrimitiveId dirtied with a different scene proxy (proxy recreated between the game thread and render thread)? |
| `dirtied-not-recreated` | Shader compilation update only. The releasing update requested a render state recreate for this primitive, but its scene info was never removed from the scene afterwards. | The request was issued but didn't result in the old scene proxy being removed. | Did the scene update that released the peers finish its removal phase (see above)? Were other primitives dirtied by the same update recreated (their consumers released, new scene infos added)? What distinguishes the holders (owner, component type, scene, timing)? What did the holders' owners do in the scene around that time (recreates, removals without re-add)? Was the primitive dirtied again by later updates with the same scene proxy? |
| `skipped-by-recreate-context` | The releasing update context recreates render states. The holder's scene info was in the scene when the context's teardown scene update executed, and it was never removed. | The context didn't select this component for its teardown and recreate. The global recreate only selects components that report themselves registered with render state created. | Was the component reporting itself unregistered or without render state at that time (e.g. being unregistered, streamed out, or still being set up)? Did it leave the scene later, and when? What do the holders share (owner, component type, scene)? Were other primitives of the same owner torn down at the teardown? |
| `selected-not-recached` | The releasing update context rebuilt static draw lists and selected this primitive (PrimitiveId + scene proxy), but this registration was never released. | The in-place rebuild didn't remove this registration. | Were the primitive's other registrations released by the first scene update after `static_meshes_queued_time`? Were new registrations made at the next scene update, and with which buffer? |
| `not-selected` | The releasing update context rebuilt static draw lists but didn't select this primitive, and the primitive stayed in the scene. | Either the primitive didn't report the updated material as used (directly or through a parent), or it was filtered out: render state not created, or not yet in the scene on the render thread. | Does one of the component's used materials depend on an updated material (compare `update_materials` with the component's materials in other updates)? When was its scene info added relative to the update? |
| `not-refreshed-by-update` | The releasing update context didn't refresh any consumers: it neither recreated render states nor rebuilt static draw lists (`refresh_mode = None`). | The caller opened the context with options that skip the refresh, but a buffer was still released inside it. | The update's options and begin callstack: which caller, and whether it expects no primitive to use the material. |
| `removed-not-released` | The scene info was removed from the scene, but this registration was never released. | The consumer's registration leaked on removal (e.g. a Nanite bin not unregistered, cached commands not removed). | Other registrations of the same primitive: were they released at removal time? Nanite bin ref counts (`events.ref_count`) on register/unregister for this bin. |
| `registered-after-release` | The consumer captured the buffer after its owner had released it. | Caching raced the invalidation, or read a stale pointer from somewhere other than the proxy's current cache. | Captured serial number vs the release's serial number; which thread and when, relative to the invalidation and the replacement evaluation. |
| `no-traced-update` | The release isn't attributed to a traced material update, so there's no dirtied list. | The buffer was released by an invalidation path that isn't instrumented as a material update, or replaced during an evaluation. | The release/invalidation callstack says which path; then check whether that path is expected to recreate consumers at all. |
| `buffer-not-released` | The owner never released the buffer in the trace. | The buffer may have been destroyed another way (owner proxy destroyed?) or may still be alive at the end. | Owner proxy destruction time vs buffer destruction; whether the buffer was destroyed at all. |
| `unclassified` | Missing data: a scene info added before tracing started, an update context without an end or without a traced teardown, a scene info added after the teardown, an update that began before the trace. | — | Inspect the holder's events directly; the reason says which data is missing. |

Group before explaining: if all holders share an owner, component type, scene or time window, the cause is probably specific to that
group. Compare holders with consumers of the same buffer that were released correctly; the difference is the most useful evidence.

## Background: how a material update should propagate

Knowing the expected sequence tells you which step failed. `material_updates.source` says which of the two flows below an update
follows (`v_material_updates` adds the names).

### Shader compilation updates (`source = ShaderCompile`)

1. **Game thread**: when shader maps finish compiling, `FShaderCompilingManager::ProcessCompiledShaderMaps` starts a material update
   (`material_updates`, identified by `update_id`, with the updated materials in `update_materials`). It enqueues the render-thread
   work, then `PropagateMaterialChangesToPrimitives` marks the render state of every primitive component using those materials dirty
   (`update_components`, with each component's used materials in `update_component_materials`). The trace records the **request**:
   the row is written just before the component's `MarkRenderStateDirty()` is called. Whether the component accepted the request,
   ignored it or dropped it later is decided by the component type's own render-state handling and is not traced.
2. **Game thread, end of frame**: dirty render states are recreated: the old scene proxy is destroyed and a new one created. These
   game-thread steps are not traced; their effect shows up on the render thread.
3. **Render thread**, possibly seconds later during loading: `SetShaderMapsOnMaterialResources_RenderThread` applies the shader maps
   (`shader_maps_applied_time`) and invalidates the uniform expression cache of every affected proxy (`CacheInvalidated`,
   `UniformBufferReleased` events carrying the `update_id`). The old buffer is released and destroyed once nothing references it. The
   next evaluation (`ExpressionsEvaluated`) assigns a new buffer with a higher serial number.
4. **Render thread, scene update**: the old primitives are removed from the scene (`primitive_scene_infos.remove_time`), releasing
   their consumers (`NaniteBinUnregistered`, `MeshDrawCommandsRemoved`); the new primitives are added and register again, capturing
   the new buffer.

### Update contexts (`source = UpdateContext`)

Edits in the editor (material and texture changes, static switches, recompiles, Apply in the material editor) wrap their changes in an
`FMaterialUpdateContext`. The update has a begin and an end on the game thread, `options` (the context's flags), and a `refresh_mode`
saying how the primitives were refreshed:
- **RecreateRenderStates / ReregisterComponents**: when the context begins, the render state of every registered component that has
  one is torn down; this is the first scene update in `update_scene_updates` for the update, and its `execute_time` is when the
  render thread removed those primitives. Then the materials change and the buffers are released (`UniformBufferReleased` events
  carrying the update's `update_id`; they come from the caller's own recache and from the recache of every dependent material instance,
  listed in `update_instances` with the render proxy each owns). When the context ends, the render states are recreated: the last
  scene update, which adds the primitives back and registers their consumers with the new buffers. Scene updates in between are
  unrelated work that happened inside the context.
- **StaticDrawLists**: no render state is recreated. After the releases, the primitives using the updated materials are selected
  (`update_static_mesh_components`) and marked on the render thread (`static_meshes_queued_time`); the next scene update removes
  and rebuilds their cached draw commands and Nanite bins, without removing the primitives from the scene.
- **None**: nothing is refreshed.

`processed = 0` means the context skipped the materials because their shader platform isn't active; the render states are still torn
down and recreated in that case.

Invariant: every consumer of the old buffer must be released before the next frame that renders after the invalidation.

Reading scene membership (`primitive_scene_infos`), per PrimitiveId:
- a removal followed by an addition with a new scene proxy is a render state recreate,
- a removal without a later addition means the component left the scene (unregistered, streamed out, destroyed), or the trace ended
  before the addition,
- a scene info still in the scene at the end only means it wasn't removed. It says nothing about whether its owner was still
  registered, or in the middle of being unregistered or streamed out; owners that tear down their render state gradually keep some
  primitives in the scene while removing others.

Consumers traced: Nanite shading bin registrations (per primitive, mesh pass and material section; `bin_id` is the shading pipeline's
map element) and cached mesh draw commands. For mesh draw commands, the buffer is read from the proxy when the commands are cached
(approximate) and removals are attributed to the materials recorded at caching time.

## Pitfalls

- Never join on raw addresses across time; scene proxies, uniform buffers and components are reused within seconds.
- Game-thread and render-thread events are not in causal order by timestamp alone: the render thread lags by up to seconds during
  loading. Order within one thread is reliable.
- A scene info's add/remove is scene membership. Recreating a render state removes the scene info and adds a new one with the same
  PrimitiveId. Traces from older engines can also remove and re-add the same scene info (e.g. on transform updates).
- A primitive dirtied with a *different* scene proxy than the one holding the buffer means the component's proxy changed between the
  dirty request and the capture; treat that separately from `not-dirtied`.
- Material names differ between tables: proxies carry the material's short name, updates the UObject's full path.
- If `meta.symbols_resolved = 0` or frames have status `NotLoaded`/`Mismatch`, callstacks are incomplete; say so.
- Don't use `meta.trace_duration` as the crash time, and don't read "never released before the end of the trace" as "held for the
  rest of the trace"; use the end of engine activity.
- A dirtied component is a requested recreate, not an accepted one.
- `update_components` (dirtied) only exists for shader compilation updates; update contexts have scene updates or a static mesh
  selection instead. Don't read an empty dirtied list of an update context as `not-dirtied`.
- A scene update belongs to the update context that was active on the game thread when it was enqueued: the most recently created one
  still alive (the innermost one for nested contexts). The first one is the teardown and the last one the rebuild, but other code running inside the context can enqueue scene
  updates in between.
- An update context's releases include the caller's own recache (e.g. the base material's proxy), not only the recached instances.

## Limits: what the trace can't show

- Why a dirty render state did or didn't lead to a recreate: component-specific handling of the dirty request and the game-thread
  recreate itself aren't traced.
- Why a recreate context didn't select a component: only the fact that it stayed in the scene across the teardown is traced.
- Scene info creation/destruction (only scene add/remove), and consumers other than Nanite bins and cached mesh draw commands (e.g. ray
  tracing cached commands, dynamic draws).
- Material updates other than compiled shader maps and update contexts: releases from material instance reparenting or resource
  initialization, material quality changes, render state recreations started directly by material code, and loading carry no
  `update_id` (`no-traced-update`). The invalidation callstack says which path it was.
- Mesh draw command removals from before the trace started.

When the evidence stops at one of these, say which question remains open and what instrumentation or repro (for example
`r.Nanite.Debug.ValidateShadingBinUB`, or tracing the relevant component's render-state handling) would answer it. Don't fill the gap
with a guess presented as fact.

## Report

Structure the answer as:
1. **Summary**: which consumers held the freed buffer and the most likely reason, with confidence.
2. **Buffer timeline**: creation, assignment, release (update and its kind, callstack), destruction, replacement, with IDs and trace
   times.
3. **Holders**: count, rule(s), grouping, the distinguishing facts, compared with correctly released consumers.
4. **Evidence**: the queries you ran and the rows that support each claim (IDs, times).
5. **Open questions and next steps**: what the trace can't answer and how to find out.
