// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_PerformanceAndOptimizations.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Blueprint.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_PerformanceAndOptimizations)

UNiagaraSkill_PerformanceAndOptimizations::UNiagaraSkill_PerformanceAndOptimizations()
{
	Description = TEXT("Performance and scalability guide for Unreal Engine Niagara systems — covers system-level foundations (bounds, tick/visibility, Trim Attributes), single-emitter consolidation, CPU vs. GPU simulation targets, renderer-side optimizations (cutouts, culling, sorting, ribbon tessellation), and scalability management (Effect Types and their Budget Scaling, per-emitter scalability gates, pooling, parameter and attribute footprint, particle mesh asset settings, Performance Mode). Use when profiling, budgeting, or optimizing Niagara effects, debugging VM/render overhead, or tuning effects across platforms and quality tiers.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Optimization Guide

## System Foundation

Foundational settings govern how a Niagara System interacts with the engine tick group and visibility manager. Misconfiguration creates fixed overhead regardless of particle count.

**Require Current Frame Data** — Disable (System Properties > Advanced) for non-moving or statically attached systems. Permits earlier tick starts, spreading CPU load. Side-effect: visible lag between effect and source. Enable for high-speed gameplay elements (projectiles, muzzle-flashes) that must track a moving socket.

**Trim Attributes** — Keep enabled. Compiler-level stripping of unused particle attributes reduces memory footprint and improves cache locality.

**Owner-velocity inheritance** — Disable owner-velocity inheritance properties when the system is not attached to a moving object, to reduce game-thread dependencies.

**Bounds:**

- *Fixed* — High performance; eliminates per-frame CPU recalculation. **Required for GPU emitters.** Caution: oversized fixed bounds on small fast-moving effects (bullet tracers) keep systems "relevant" when off-screen, wasting cycles.
- *Dynamic* — **CPU emitters only — GPU simulations must use Fixed bounds.** Use Dynamic only when scale varies wildly between instances of the same system.

**Initial Streaming Bounds** — System-level property (set on the System block, not per-emitter). Defines a volume covering the initial spawn area so the renderer registers the system immediately on activation, before dynamic bounds are calculated.

---

## Emitter Architecture: Consolidation

Every emitter incurs fixed per-frame CPU overhead, *regardless of Sim Target*. System Spawn/Update and Emitter Spawn/Update scripts always run on the CPU through the Niagara VM — only the Particle scripts move to the GPU when the emitter's Sim Target is GPU. Switching an emitter to GPU does not eliminate its per-emitter CPU cost. Architecture choices directly determine total work per frame. **Reducing emitter count is the primary lever — and it applies to GPU emitters just as much as to CPU ones.**

**Single-emitter consolidation** — Use a single emitter with multiple renderers to share simulation logic across visual components. Common pattern: one emitter drives a Sprite renderer (smoke), a Light renderer (glow), and a Mesh renderer (debris) from the same particle stream.

**Multi-source sampling within one emitter** — Replace N near-identical emitters (e.g. four character-trail emitters, one per bone) with a single emitter that hosts N spawn modules — one per source. Set the **Spawn Group** input on each spawn module to a distinct ID; particles inherit that ID via `Particles.SpawnGroup`. Downstream modules branch on `Particles.SpawnGroup` to pick the correct transform / color / lifetime / etc. for that group. Cuts VM overhead linearly with N.

**Inter-particle / cross-emitter reads** — Prefer the **Attribute Reader** data interface (the foundation of `SampleParticlesFromOtherEmitter` / `SpawnParticlesFromOtherEmitter`) over Event Handlers for cross-emitter data reads. Event Handlers are still valid for genuinely event-triggered logic, but they pay a higher per-crossing cost than Attribute Reader and shouldn't be used as a general data-passing path.

---

## Simulation Targets: CPU vs. GPU

Choosing a simulation target balances GPU parallelization against CPU granularity and platform thermal/memory headroom.

**Heuristic** — Emitters that comfortably exceed ~100 simultaneous particles and don't gate gameplay or readable silhouette are good candidates for GPU. The threshold is a heuristic, not a hard rule.

**Readable-baseline rule** — On platforms without compute support, every emitter that contributes to the *minimum readable look* must be CPU. GPU emitters are scalability-gated additions, not the readable baseline. (See Niagara Authoring Rules — Sim Target.)

**SIMD architecture** — The Niagara VM mimics SIMD (Single Instruction, Multiple Data), letting scripts run on both CPU and GPU. The GPU benefits most from this parallelization.

**GPU granularity** — GPU resources are not infinitely divisible. Simulation work is dispatched in fixed-size waves/warps whose width depends on the GPU architecture (typically tens of threads). A single particle consumes the same wave/warp slot as a full wave, so emitters running well below one wave waste the same hardware as a fully-populated wave.

**Platform considerations** — Mobile/Switch projects are typically GPU-bound; keep simple simulations on CPU to preserve GPU headroom. CPU-bound PC projects benefit from offloading even moderate-count simulations to GPU.

---

## Renderer Optimization

The renderer is the final gate for GPU performance, primarily impacting overdraw, instruction count, and index buffer usage.

**Sprite Renderer:**

- *Cutout Textures* — Reduces transparent-area overdraw substantially. Default to enabled for any translucent material with significant empty space.
- *Distance Culling* — Hard distance thresholds to kill render calls for distant, sub-pixel effects.

**Mesh Renderer** — Enable **Per-Particle Frustum Culling** and **Distance Culling** to avoid processing particles outside the view cone.

**Ribbon Renderer** — Historically expensive. Disable Ribbon Tessellation unless high-fidelity curves are visually required.

**Decal & Light Renderers** — Built-in Niagara alternatives to spawning separate Actors. Constraint: Light renderer particles do not cast shadows; disable on low-tier platforms. Pair with the corresponding Decal/Light Attribute modules in Particle Update so the renderer reads the right attributes.

**Sorting** — Sort Mode defaults to `None` on renderers and should stay there whenever blending allows. Any other Sort Mode adds GPU overhead and extra index-buffer memory; reach for `View Distance` or `Custom Ascending/Descending` only when overlap artifacts demand it.

---

## Scalability Management

)NGSKILL")
		TEXT(R"NGSKILL(Effect Types, per-emitter scalability gates, pooling, parameter/attribute footprint, and particle mesh asset settings together provide the framework for maintaining frame rates across hardware tiers and runtime load. The subsections below cover each lever in turn.

### Effect Types & Culling

**Use existing Effect Types. Never create a new Effect Type without confirming first.**

**Picking the right Effect Type for a new system.** When assigning a new system to an Effect Type, pick along two axes:

- **Gameplay vs Environment.** Gameplay-significant effects (impacts, ability feedback, hits, status visualizations) carry tighter culling — instant visibility cull, higher budget priority — because they're fire-and-forget and the player is actively reacting to them. Environmental effects (ambient smoke, fire, drift, world-fill particles) carry looser culling and lower budget priority because they're scenery, not feedback.
- **Burst vs Looping.** Burst effects are short-lived one-shots — instant visibility cull is fine because the effect is over before pop-in/pop-out matters. Looping effects need a small delay on visibility cull to avoid flicker as the camera pans.

The combination gives four canonical buckets — Gameplay-Burst, Gameplay-Looping, Environment-Burst, Environment-Looping — and a project's Effect Type asset names typically map to these. Pick the bucket that matches both axes; if no project Effect Type matches, ask the user (don't create a new one without confirmation).

Effect Types apply global culling/behavior rules (Significance Handlers) to all systems that reference them:

- *Distance Culling* — Stop ticking particle systems beyond a set player distance.
- *Instance Count Limits* — Cap max active systems per-system or per-Effect Type.
- *Visibility Culling* — Disable off-screen systems. Use instant culling for fire-and-forget effects (impacts); add delay for looping effects to prevent pop-in/out.
- *Cull Proxy Mode* — Reuse an already-simulated effect (e.g. copy a torch fire) to save tick cost (still incurs render cost).

**Budget Scaling (per Effect Type).** The Effect Type asset has a Budget Scaling section that drives reactive culling against the project's global performance budget. Properties live on the Effect Type, not on individual systems:

- *Max Global Budget Usage* — A 0–1 (or higher) threshold. When the global budget usage exceeds this value, every system that references this Effect Type is culled. The primary "auto-disable non-critical effects under load" lever.
- *Max Distance Scale by Global Budget Use* — Curve. As budget usage rises, the cull distance for systems of this Effect Type shrinks along the curve.
- *Max Instance Count Scale by Global Budget Use* — Curve. As budget usage rises, the maximum number of concurrent instances across all systems of this Effect Type is reduced along the curve.
- *Max System Instance Count Scale by Global Budget Use* — Same curve mechanic, but applied per-system rather than across the whole Effect Type.

The global performance budget itself is a project-side configuration (CVars under `fx.Budget.*`). Artists configure the *reactions* on the Effect Type asset — the engine measures the budget for them.

### Scalability Settings

Per-system controls that layer on top of the project's Effect Types. Effect Types apply rules across every system that references them; the controls below let an individual System adjust or override that behavior.

- *Emitter Scalability* — Set mode to `Self` to cull individual emitters independently of the System (e.g. cull embers at distance, keep main fire/smoke).
- *Spawn Rate Modifiers* — Reduce spawn percentage by quality level (e.g. 50% on Low).
- *Per-emitter and per-renderer scalability gates* — Individual emitters and individual renderers can be flagged to run only on specific quality tiers (e.g. an ember emitter set to High / Epic / Cinematic only; a low-fidelity stand-in renderer set to Low / Medium only). Emitters/renderers gated off for the active tier are skipped entirely — they incur no simulation or render cost.
- *Per-platform overrides* — Within those quality-tier gates, individual platforms can be added or subtracted explicitly (e.g. enable on High but force-disable on a specific console; force-enable on Low for a hero platform). This is the standard mechanism for tailoring an effect across platforms without forking the asset.

### Pooling

**Pooling is set by the spawn site, not on the Niagara asset.** The Blueprint or C++ that spawns the system chooses the Pooling Method on the spawn call (e.g. the `Pooling Method` parameter on `Spawn System At Location` / `Spawn System Attached`). Pooled systems are kept in memory after deactivation instead of being destroyed and garbage-collected, so the next spawn skips construction cost.

Best for frequently spawned/removed, moderate-volume effects. Method choice:

- *Auto-release* — Fire-and-forget effects (impacts, hit reactions). System auto-returns to the pool when its emitters complete.
- *Manual release* — Gameplay-duration effects (character on fire, persistent buff aura). The owning gameplay code is responsible for returning the handle to the pool when the effect should end.

When advising on pooling, direct the user to the spawn site (Blueprint node / C++ call) — there is no asset-side toggle that turns pooling on for a Niagara System.

### Parameter & Attribute Footprint

Two distinct memory levers — one on User Parameters, one on per-particle attributes:

- *Remove unread, unwritten User Parameters* — Delete parameters with `0|0` reads/writes (check by selecting the System node and each emitter in turn). They cost memory and serialization with no payoff.
- *Pack flag groups into Int32* — A Bool occupies the same per-particle storage as a Float or Int32. When several flags travel together, store them as bits inside a single Int32 and unpack with bitwise ops, instead of carrying multiple Bool attributes.

)NGSKILL")
		TEXT(R"NGSKILL(### Particle Mesh Asset Settings

Static meshes used by Mesh Renderers carry asset-side properties that can be safely stripped when the mesh is only ever used as a particle:

1. Remove collisions from the static mesh asset.
2. Disable "Cast Shadow" on the LOD (especially for transparent materials).
3. Set "Distance Field Resolution Scale" to 0.0.
4. Strip unnecessary UV channels.

### Burst Management

Avoid massive single-frame spawns. Spread large particle counts across multiple frames to prevent CPU hitches.

---

## Performance Mode

Enable **Performance Mode** in the Niagara Editor to preview release-tier performance. This triggers:

1. **Bake Rapid Iteration Parameters** — Flattens values, removing dynamic calculation overhead.
2. **Trim Attributes** — Finalizes stripping of unused data.
3. **Disable Debug Switches** — Purges development logic from the simulation.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded. The Niagara Overview and General Rules establish the architectural baseline.
- **Niagara Authoring Rules** — Sim Target and Lifecycle sections set the runtime baseline that this skill optimizes against.
- **Niagara Renderers** — for renderer-side cost levers (Sprite cutout textures, Mesh per-particle frustum culling, Ribbon tessellation, Sort Mode) and the renderer-material pairings that affect runtime cost.
- **Niagara Cleanup** — for orphan-module / orphan-parameter removal that frees both runtime cost and authoring confusion.
- **Niagara Material Fundamentals** — for material-side cost (texture sample counts, branch points, flipbook variant choice). Material cost is part of the renderer-side budget covered in the Renderer Optimization section above.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
