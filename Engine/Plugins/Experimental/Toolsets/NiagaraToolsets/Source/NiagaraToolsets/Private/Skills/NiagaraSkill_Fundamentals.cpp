// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Fundamentals.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Blueprint.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Fundamentals)

UNiagaraSkill_Fundamentals::UNiagaraSkill_Fundamentals()
{
	Description = TEXT("Required reading, **in full**, for ALL Niagara operations in Unreal Engine — asset creation, modification, and configuration. Partial reads will miss critical rules. Entry point to the Niagara skill suite; the skill itself contains the suite map and routes the agent to core companions, specialized horizontals, per-class authoring skills, and the materials skill set.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Fundamentals

## Skill Suite Map

This skill is the entry point to the Niagara skill suite. Load companion skills on top of this one based on the work at hand.

**Core companions — load alongside Fundamentals for routine authoring:**

| Skill | Load when |
|---|---|
| Niagara Authoring Rules | Adding, removing, or configuring modules; picking a sim target; choosing module ordering; or any practical authoring decision. Virtually all authoring tasks. |
| Niagara Templates | Creating or modifying a Niagara System or Emitter — covers the mandatory template search and the create / modify procedures. |
| Niagara Renderers | Picking a renderer, configuring renderer properties, or wiring Niagara modules to renderer expectations. |

**Tool / inspection skills — load before the relevant tool calls:**

| Skill | Load when |
|---|---|
| Niagara Toolset Info | Asset discovery, enum lookups, search-scope decisions. Includes the mandatory `FindNiagaraScripts` visibilities filter rule. |
| Niagara Toolset System | Operating on a Niagara System asset — Schema / Topology / Data layering, the `GetSystemInfo`-first workflow, diagnostics. |
| Niagara Toolset Component | Runtime read / write of a Niagara Component's User Parameters or System assignment. |
| Niagara Toolset Blueprint | Building a Blueprint actor wrapper around a Niagara System or Component. |

**Reference skills — load for specific reference data:**

| Skill | Load when |
|---|---|
| Niagara Reference | Picking particle sizes / velocities — covers the Real-World Scale Reference and grows over time. |
| Niagara HLSL | Reaching for an HLSL Stack Input. |
| Niagara Blueprint Interop | Wiring Blueprint to a Niagara System (User Parameters, enum SetVariables, Set Niagara Variable nodes). |

**Specialized horizontals — load on demand:**

| Skill | Load when |
|---|---|
| Niagara Cleanup | Inspecting a system for orphaned modules, unused User Parameters, mismatched state, or leftover content after modifications. |
| Niagara Coordinate Spaces | Authoring or debugging effects whose particles need specific Local / World / Simulation Space behavior. |
| Niagara Performance and Optimizations | Profiling, budgeting, or optimizing — system foundations, single-emitter consolidation, scalability, Effect Types and Budget Scaling. |
| Niagara Lead + Trail Setup | Trails where the lead is a particle simulated inside Niagara (orbital tendrils, magic spirals, computed paths). |
| Niagara Sprite Tumbling | Sprite particles that need to visibly tumble / spin (leaves, paper, confetti). |

**Per-class authoring skills — load by effect intent:**

| Class skill | Use for |
|---|---|
| Niagara Impact | One-shot contact bursts: bullet impact, melee strike, projectile contact, water splash. |
| Niagara Sparks | High-count fast-moving sprite spray: impact sparks, embers, grinder, fireplace. |
| Niagara Explosion | Heavy layered area-effect detonations; also covers the Shockwave / Pressure Ring sub-pattern. |
| Niagara Attached Trails | Trails behind external world actors: projectiles, vehicles, anim-notify-driven melee swings. |
| Niagara Character Status Effects | Looped state visualizations on actors: buff / halo / aura, heal / regen, status debuff. |
| Niagara Fire | Looped flames and one-shot flame-burst events. |
| Niagara Beam | Connecting effects between two world points: laser, lightning bolt, tether, channeled beam. |
| Niagara Decal | Surface-projected marks: bullet holes, scorch, footprints, blood splats, ground status markers. |
| Niagara Indicator | World-space or screen-space gameplay markers: objective markers, interaction prompts, beacons. |
| Niagara Ambient Drift | Sparse long-lived environmental particles: snow, leaves, motes, fireflies, butterflies. |

**Materials skill set** — five Niagara Material skills covering Sprite Card / Mesh Particle / Ribbon / Decal master and instance authoring. See Niagara Renderers — Materials Companion Skill Set for the full breakdown and load triggers.

---

## Niagara Overview

**Niagara System** — the primary effect asset. Contains one or more Emitters and exposes User Variables to external consumers (gameplay, Blueprint, animation).

**Niagara Emitter** — owns and controls particle behavior inside a System. Can be a standalone asset (reusable across Systems) or live inline in one System. Owns the Renderers that visualize the particles.

**Script Stack** — scripts operate at three levels, outer to inner: **System → Emitter → Particles**. Each level has a *Spawn* script (initial state, runs once when that level spawns) and an *Update* script (per-frame evolution). A script can write data only at its own level but can read from any enclosing level — Particles can read Emitter and System; Emitter can read System.

**UNiagaraScript** — three varieties the agent will encounter:

- **Module Script** — defines a Module that appears in a Script Stack. Has named Inputs and Outputs.
- **Dynamic Input** — provides a single output value inline as an input to another module. Example: `FloatFromCurve` produces a float from a curve. Can chain.
- **Function Script** — reusable logic callable from Modules and Dynamic Inputs.

**Stack / Module Inputs** — five types:

- *Local* — inline constant value.
- *Linked* — bound to another accessible variable of the same type.
- *HLSL Expression* — single rvalue HLSL expression (e.g. `float4(1,0,0,1)`).
- *Data Interface* — a Niagara Data Interface object.
- *Dynamic Input* — inline Dynamic Input module producing the correct type.

**Type System** — uses UScriptStructs, UEnums, or UClass references. For 3D positions use `NiagaraPosition` (not `FVector`) for LWC compatibility. Other types map to common engine structs (FVector for non-position vectors, FQuat, etc.).

---

## General Rules

)NGSKILL")
		TEXT(R"NGSKILL(- **DO NOT modify assets in the Engine folder.**
- **Stateless / Lightweight Emitters (LWE) are not exposed by this toolset.** LWE is a base-UE Niagara feature — the engine ships it as a low-overhead alternative to stateful emitters — but the current toolset surface doesn't expose authoring or inspection tools for it, so it's out of scope here. Author stateful emitters and rely on single-emitter consolidation, scalability gating, and Effect Type budgets to keep cost low.
- **Niagara Data Channels (NDC, Niagara Data Channel Islands) are not exposed by this toolset.** NDCs are a base-UE Niagara feature — the engine ships them and project content (e.g. `/Game/NiagaraExamples/FX_NDC/`) uses them — but the current toolset surface doesn't expose authoring or inspection tools for them, so they're out of scope here. For high-volume aggregated effects (muzzle flashes, bullet hits, tracers) use single-emitter consolidation, pooling, and Effect Type Budget Scaling instead.
- **Unset values default to type zero** (float 0, bool false, vector (0,0,0), quaternion identity, string "").
- **Some inputs are gated behind a mode enum or edit-condition bool.** Set the gate, re-run `GetSystemInfo()`, then set the value.
- **Don't assume a field is auto-configured if it's empty.**

---

## Module Namespace in Linked Attributes

Reference a module's output via Linked Input using its **actual instance name**, not the literal `MODULE`. Format: `<Stack>.<ModuleName>.<AttributeName>` where Stack is `System`, `Emitter`, or `Particles`.

- ✅ `Particles.StaticMeshLocation.SampledNormal`
- ❌ `Particles.Module.SampledNormal`

If unsure of the name, call `GetSystemInfo()` and inspect an existing linked input.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
