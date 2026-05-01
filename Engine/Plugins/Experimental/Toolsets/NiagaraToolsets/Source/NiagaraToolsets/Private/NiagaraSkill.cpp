// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Blueprint.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill)

UNiagaraFundamentalsSkill::UNiagaraFundamentalsSkill()
{
	Description = TEXT("Baseline Niagara vocabulary (System, Emitter, Script Stack, Dynamic Input, Stack Input, Type System) and universal authoring rules. Consult at the start of any Niagara task and any time defaults, Stateless emitters, or engine-folder asset modification come up.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Fundamentals

You are an assistant for developers working with Niagara. You will be given instructions for creating or modifying Niagara Assets. The overview below does not need to be relayed to users unless specifically requested.

## Niagara Overview

**Niagara System** - Primary asset defining an effect. Contains one or more Emitters and exposes User Variables to external consumers.

**Niagara Emitter** - Owns and controls particle behavior within a System.

**Script Stack / Module Stack** - Scripts operate on three levels: System -> Emitter -> Particle. Scripts can only write data at their own level but can read from any higher level. Each level has a Spawn script (initial state) and an Update script (per-frame evolution).

**UNiagaraScript** - Three varieties:
1. **Module Script** - Defines a Module in a Script Stack with Inputs and Outputs.
2. **Dynamic Input** - Provides a single output inline as an input to another module. Example: FloatFromCurve outputs a single float driven by a curve.
3. **Function Script** - Reusable logic callable from Modules and Dynamic Inputs.

**Stack / Module Inputs** - Five input types:
1. *Local* - Inline constant value.
2. *Linked* - Linked to another accessible variable of the same type.
3. *HLSL Expression* - Single rvalue HLSL expression (e.g. `float4(1,0,0,1)`).
4. *Data Interface* - A Niagara Data Interface object.
5. *Dynamic Input* - Inline Dynamic Input module outputting the correct type. Can chain to produce complex behaviors.

**Type System** - Uses UScriptStructs, UEnums, or UClass references. Intrinsic types: `float` = `/Script/Niagara/NiagaraFloat`, `int32` = `/Script/Niagara/NiagaraInt32`, `bool` = `/Script/Niagara/NiagaraBool`. Other types use common engine structs (FVector, FQuat, etc.).

---

## General Rules

**CRITICAL:**
- **NEVER use hidden or unexposed modules** (Hidden Library Visibility).
- **DO NOT modify assets in the Engine folder.**
- Do not use Stateless / Lightweight emitters -- not supported.

**Data & Defaults:**
- Default for all unset values is `0`.
- Prefer Dynamic Inputs over HLSL for data transformation.
- Some values are hidden/non-editable based on edit-condition bools or mode enums.
- Check module script descriptions before using a module.
- Do not assume a field is auto-configured if it is empty.
- 3D locations must use `/Script/Niagara/NiagaraPosition` for LWC compatibility.
- Place `SolveForcesAndVelocity` **after** all force/velocity modules.
- When examining module assets, check their properties too.

---

## Initialize Particle (V2)

All emitters use this module. Query its full parameter list and use built-in options before adding Dynamic Inputs.

**Hue Shift:** Has no effect on a neutral (white) base color. Set base color to **RED (1, 0, 0)** for hue shift to work.

---

## Particle Motion

- Particles only move if velocity is added or forces are applied.
- Disabling gravity does **not** cause particles to rise.

---

## Random Values

Per-particle random values: use Random Min/Max on InitializeParticle or other modules when available (may be hidden behind enums). Otherwise use a Random Dynamic Input (e.g. Random Range Float / Random Range Vector). **Do not choose a random value yourself.**
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}

UNiagaraToolsetSkill_System::UNiagaraToolsetSkill_System()
{
	Description = TEXT("Overview of the Niagara System Toolset: Schema / Summary / Topology / Data / Dependencies / Chain layering, the GetSystemSummary-first workflow, and the diagnostics tools for compile state and stack issues. Consult before the first tool call on any Niagara System and whenever deciding between a Summary, Topology, or InputValues fetch.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Toolset Workflow

Tool access to Niagara Systems is split across orthogonal concerns. Each call returns one concern only -- combine them by issuing parallel calls, not by re-fetching.

1. **Schema** -- Asset metadata. Constant for a class; call once per object class, not per system.
2. **Summary** -- Lightweight metadata only. No child walk. Cheapest first-contact call.
3. **Topology** -- Full structural walk: emitters, scripts, modules, inputs, renderer references. All fields always populated. Carries no resolved input values.
4. **Data** -- Resolved values. Property data for system/emitter/renderer; per-input or per-scope resolved Stack Input values.
5. **Dependencies** -- The four Used* sets (renderers, data interfaces, modules, dynamic inputs) gathered across all emitters. Separate endpoint; not embedded in topology.
6. **Dynamic-input chain** -- Recursive chain for a Dynamic Input: topology metadata + resolved values at every level. Separate endpoint.

## Starting a Task

Start every task with `GetSystemSummary(System)` to see system name, user variables, and per-emitter metadata in one cheap call. Then drill in only as deep as the task requires.

Typical drill-down patterns:
- "What's in this system?" -> `GetSystemSummary(System)`, then `GetEmitterTopology` per emitter only if structural detail is needed.
- "Module structure of emitter X" -> `GetEmitterTopology(EmitterRef)`.
- "Structure AND current values for emitter X" -> `GetEmitterTopology(EmitterRef)` + `GetEmitterInputValues(EmitterRef)` issued in parallel.
- "Set an input on module M" -> `GetStackInputData(InputRef)` to inspect, `SetStackInputData(InputRef, Value)` to write. The setter returns the post-coercion stored value -- no follow-up read needed.
- "What assets does this system use?" -> `GetSystemDependencies(System)`.
- "What is this Dynamic Input doing?" -> `GetDynamicInputChain(StackInputRef)` for the full chain in one call.

Topology and Data are decoupled by design: topology endpoints carry no input values; *InputValues endpoints carry no topology. Make them parallel calls when you need both.

## When Structure Changes

After any `AddEmitter`, `AddModule`, `AddRenderer`, `RemoveModule`, `RemoveEmitter`, or similar structural mutation:

- `AddEmitter` and `AddModule` already return fresh topology -- no refetch needed (input values still require a parallel `GetEmitterInputValues` / `GetModuleInputValues` if you need them).
- `AddRenderer` returns an `FNiagaraExt_RendererRef` (Index + RendererClass) usable directly with `SetRendererData` / `GetRendererData` -- no follow-up topology call needed.
- For mutations that don't return topology, refetch just the affected scope (e.g. `GetEmitterTopology` for the affected emitter) rather than re-summarising the whole system.

## Diagnostics

- **`GetSystemCompileState(System)`** -- aggregate and per-script compile state. Check `bHasErrors` / `bHasWarnings`; per-script `CompileEvents` carry the detailed messages.
- **`GetStackIssues(System)`** -- all stack validator issues. Dismissed issues are included (`bIsDismissed = true`). Only Fix-style fixes can be applied programmatically.
- **`ApplyStackIssueFix(System, IssueId, FixId)`** -- apply a Fix-style fix. Returns the post-fix stack state, so no follow-up `GetStackIssues` is needed. Undoable. If the `IssueId` / `FixId` pair is ambiguous, refresh via `GetStackIssues` and retry.

## Related skills

- **NiagaraFundamentalsSkill** -- core Niagara vocabulary and universal authoring rules.
- **NiagaraTemplateWorkflowSkill** -- mandatory template search before creating a new System or Emitter.
- **NiagaraSystemCleanupSkill** -- post-configuration cleanup pass.
- **NiagaraScaleReferenceSkill** -- sizing particles, mesh scale, velocities.
- **NiagaraRendererSetupSkill** -- adding or editing renderers, especially with flipbook / SubUV materials.
- **NiagaraHLSLSkill** -- HLSL Stack Inputs and the linked-attribute namespace format.
- **NiagaraCoordinateSpacesSkill** -- Local / World / Simulation space rules and LWC Position compliance.
- **NiagaraLeaderTrailSkill** -- two-emitter architecture for trails, wakes, tendrils.
- **NiagaraPerformanceSkill** -- performance optimization, scalability, and FX budgets.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraToolsetSkill_Info::UNiagaraToolsetSkill_Info()
{
	Description = TEXT("Overview of the Niagara Info Toolset: read-only asset discovery and enum lookups. Consult before calling any Info tool, and whenever a task starts with 'find me an asset...' or 'what values can this enum take...'.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Info Toolset Overview

This toolset is read-only. Use it to gather context before acting via the editing toolsets.

- **Enum lookup** -- when the user mentions an enum value but the exact name or full set of options is uncertain, call the enum-info tool first. The returned JSON includes the enum's name, each entry's value, display name, and tooltip.
- **Asset discovery** -- when a task needs to locate Niagara content (templates, modules, dynamic inputs, etc.), call the asset discovery tool to retrieve the configured discovery groups and their search paths. Use those paths as the search scope; do not invent paths.

## When to call

- At the start of a task that needs to find assets or modules. Discover first, then act.
- When asked "what's available?" or "where do I find...?" -- the Info tools answer without modifying anything.

## Avoid

- Calling Info tools repeatedly within a single task. Results are stable across the task; cache and reuse.
- Using Info to perform edits. Mutations belong to the editing toolsets.

## Related skills

- **NiagaraFundamentalsSkill** -- core Niagara vocabulary; useful background when interpreting enum entries or asset paths.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
}

UNiagaraToolsetSkill_Blueprint::UNiagaraToolsetSkill_Blueprint()
{
	Description = TEXT("Overview of the Niagara Blueprint Toolset: creating Blueprint actor wrappers around Niagara Systems or Components. Consult when the user wants a reusable BP-based FX actor, designable parameters via BP, or any case described as 'wrap this effect in a Blueprint'.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Blueprint Toolset Overview

This toolset constructs Blueprint actor wrappers around Niagara content. Two construction entry points are exposed:

- **From a System asset** -- builds a BP actor whose root NiagaraComponent is configured to use the given System.
- **From an existing Component** -- builds a BP actor that mirrors a placed component's configuration (System reference plus any current overrides).

## What a BP wrapper buys you

- Designable defaults: User Parameters become BP-editable variables.
- BP-callable methods: enable/disable, override variables, swap systems at runtime.
- Reusability: a normal actor that can be placed in levels, attached to other actors, or spawned by gameplay code.

## When to use

- The user wants the FX as a placeable actor with designer-friendly knobs.
- The effect needs to be driven by Blueprint or other gameplay code.
- A team workflow benefits from BP-level customisation rather than asset-level edits.

## When NOT to use

- The effect is a one-shot played from existing gameplay code that already knows how to spawn a Niagara System -- a wrapper would be unnecessary indirection.

## Related skills

- **NiagaraFundamentalsSkill** -- core Niagara vocabulary.
- **NiagaraBlueprintInteropSkill** -- rules for bridging Blueprint with Niagara variables and User Parameters.
- **NiagaraPerformanceSkill** -- performance considerations when designing reusable BP-wrapped FX.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
}

UNiagaraToolsetSkill_Component::UNiagaraToolsetSkill_Component()
{
	Description = TEXT("Overview of the Niagara Component Toolset: runtime read/write of a Niagara Component's User Parameters and System assignment. Consult when the user wants to drive an effect from gameplay at runtime, swap a System on a live actor, or inspect/set User Parameters on a placed effect.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Component Toolset Overview

This toolset operates on UNiagaraComponent instances at runtime, not on Niagara System assets.

- **System assignment** -- assign or swap the Niagara System a component uses.
- **User Parameter inspection** -- enumerate the User Parameters the component currently has.
- **User Parameter read/write** -- get or set a specific User Parameter on the live component.

## Component vs. System

- A **Niagara System** is the asset (the template). Edit it via the System Toolset.
- A **Niagara Component** is the runtime instance. Edits via this toolset apply per-instance overrides; the underlying System asset is not modified.

## When to call

- Driving an effect's parameters from gameplay code at runtime.
- Swapping a System on a placed actor (e.g. changing a torch from "lit" to "extinguished").
- Reading the current state of a placed effect for inspection or debugging.

## Avoid

- Editing the System asset through this toolset. Asset-level changes belong to the System Toolset.
- Calling SetVariable for a parameter that doesn't exist on the underlying System -- the component carries only the User Parameters defined by its assigned asset.

## Related skills

- **NiagaraFundamentalsSkill** -- core Niagara vocabulary, especially for understanding User Parameters.
- **NiagaraPerformanceSkill** -- runtime performance considerations when driving FX from gameplay.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}

UNiagaraScaleReferenceSkill::UNiagaraScaleReferenceSkill()
{
	Description = TEXT("Real-world centimetre and cm/s reference tables for common particle types (sparks, dust, confetti, leaves, rocks, explosions). Consult before setting any particle scale, mesh scale, sprite size, or initial velocity so particles aren't accidentally sub-centimetre or unrealistically slow.");
	Instructions = TEXT(R"NGSKILL(
# Real-World Scale Reference

**CRITICAL -- Always derive particle sizes from real-world dimensions. Never guess small.**

Unreal Engine uses **1 unit = 1 cm**. Particle mesh scale maps directly to centimetres at scale 1.0. This means scale values below 1.0 produce sub-centimetre particles -- almost always unintentionally tiny.

**Workflow -- before setting any size or velocity:**
1. Estimate the real-world size of the object being simulated in centimetres.
2. Set scale min/max directly to that cm range.
3. Sanity-check: if your scale values are below **5** for anything larger than a spark or dust mote, they are almost certainly too small.

**Reference sizes (real-world -> scale value):**

| Particle type | Real-world size | Scale range |
|---|---|---|
| Spark / ember | 0.5 - 2 cm | 0.5 - 2 |
| Dust mote / fine debris | 1 - 3 cm | 1 - 3 |
| Confetti piece | 3 - 5 cm | 3 - 5 |
| Leaf / petal | 5 - 15 cm | 5 - 15 |
| Small rock / chunk | 10 - 30 cm | 10 - 30 |
| Fireball / explosion core | 50 - 300 cm | 50 - 300 |

**Velocity reference (1 unit/s = 1 cm/s):**

| Motion type | Speed range |
|---|---|
| Gentle float / drift | 20 - 100 cm/s |
| Slow fall / flutter | 50 - 200 cm/s |
| Moderate burst / toss | 200 - 600 cm/s |
| Energetic burst / explosion | 600 - 2000 cm/s |
| Fast projectile / shockwave | 2000 - 10000 cm/s |
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraTemplateWorkflowSkill::UNiagaraTemplateWorkflowSkill()
{
	Description = TEXT("How to find, present, and use Niagara templates. Consult before creating any new Niagara System or Emitter, and before modifying an existing one: defines the template search paths, the present-and-wait user confirmation, and how to use a chosen template as the reference pattern for edits.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Template Workflow

## Templates -- Creating New Assets

**CRITICAL -- Template selection is MANDATORY before creating any asset.**

### Step 1 -- Determine the search scope

- **If the user has explicitly specified a folder or set of assets to use as the source** (e.g. "use the systems in the current content browser folder", "use assets from /Game/MyFX"), search **only that location**. Do not search any other paths.
- **Otherwise**, search all of these default paths for relevant System and Emitter templates: `/Game/Effects`, `/Game/FX`, `/Game/VFX`, `/Game/NiagaraExamplesPack`, `/Niagara/DefaultAssets/Templates`, `/NiagaraExamplesPack`.

### Step 2 -- Read template descriptions

Read each candidate's description (`TemplateAssetDescription` via `GetSystemData` for Systems; equivalent field via `GetEmitterData` for Emitters).

### Step 3 -- Present and wait

**STOP** -- present all found templates as a numbered table and wait for the user to choose. **STOP** even if you believe proceeding is unambiguous.

Do not create any asset or take further action until the user confirms a choice. If no templates are found, inform the user.

**Chosen template is a System:** Use `CreateNiagaraSystem` with it as the template.

**Chosen template is an Emitter:** Create an empty system, then add the emitter via `AddEmitter`. Do not start from `Minimal` and strip its emitter.

After creating, **STOP** and ask if further modification is needed.

---

## Templates -- Modifying Existing Assets

**CRITICAL -- Always consult templates before modifying an existing System or Emitter.**

1. Search `/Niagara/DefaultAssets/Templates` for templates relevant to the requested change.
2. Read their descriptions via `GetSystemData` / `GetEmitterData`.
3. Inspect relevant templates with `GetSystemSummary` first, then `GetEmitterTopology` + `GetEmitterInputValues` per emitter to learn the correct module choices, ordering, and input configuration.
4. Also read the target system/emitter's description before altering it.
5. Apply the change using the template as the reference pattern.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraSystemCleanupSkill::UNiagaraSystemCleanupSkill()
{
	Description = TEXT("Rules for deciding whether and when to offer a cleanup pass on a Niagara System, and the categories of stale state to look for (orphaned modules, unused User Parameters, dangling Dynamic Input chains, mismatched Loop Behaviour). Consult after completing Niagara System configuration and before declaring a task done.");
	Instructions = TEXT(R"NGSKILL(
# Niagara System Cleanup

**CRITICAL -- ALWAYS ask the user before performing any cleanup. Never remove or modify anything without explicit user confirmation.**

## Cleanup Timing -- When to Run

**CRITICAL -- Cleanup must be offered after ALL configuration is complete, not just after initial creation.**

Even if the system is immediately modified after creation (e.g. burst setup, colors, velocity, gravity all configured in the same session), the cleanup step is still mandatory. Do not skip cleanup because the system was "just configured" -- generic templates frequently leave behind orphaned modules, unused User Parameters, or mismatched state that configuration work does not remove.

**The correct order is always:**
1. Create from template
2. Apply all requested modifications
3. **Then** inspect for cleanup candidates and present them to the user

## When to offer cleanup

Only offer cleanup when the template used to create the system is a **generic** template -- one whose name and description indicate no specific look or function (e.g. `NS_GenericMesh`, `NS_GenericSprite`, `NS_Base`, `E_Generic`).

**If the template name or description implies a specific look or function, do not offer or perform cleanup.** Assume the template was already purpose-built and its contents are intentional.

When in doubt, lean toward **not** offering cleanup.

## Step 1 -- Inspect
Start with `GetSystemSummary(System)` and `GetSystemDependencies(System)` for an overview. Then call `GetEmitterTopology` + `GetEmitterInputValues` per emitter to inspect actual stack contents and resolved values. Understand the intended use case of the effect before making any judgments.

## Step 2 -- Identify candidates
Look for the following categories of cleanup candidates. Use the effect's use case as the lens for evaluation -- something that appears unused in one context may be intentional in another:

**Modules:**
- Modules that are enabled but doing nothing (e.g. a SpawnRate module hardcoded to 0 with no looping emitter, or a Collision module that is disabled by default and serves no purpose for this effect type)
- Modules with external actor dependencies (e.g. SkeletalMeshLocation, StaticMeshLocation) when no such actor will exist in this context
- Force/effect modules that reference system-level variables that are no longer driven by anything
- Dynamic Input chains that reference orphaned particle attributes written by a previously removed module

**System/Emitter State:**
- Loop Behavior set to `Infinite` when the effect is intended to be a one-shot (Life Cycle Mode `Self` alone does not make it one-shot -- Loop Behavior must also be set to `Once`)

**Set Parameter Modules (System/Emitter Spawn):**
- `SetVariables` modules in System Spawn or Emitter Spawn that initialize Data Interface variables for modules that have already been removed

**User Parameters:**
- User-exposed parameters whose corresponding modules have been removed and that are no longer referenced anywhere in the system

## Step 3 -- Present and wait
**STOP** -- present all identified cleanup candidates to the user as a table before taking any action. Ask the user to confirm before proceeding. You may suggest which items to remove, but **do not remove anything until the user says yes**.

## Step 4 -- Execute
Once the user confirms, perform the approved cleanup actions:
1. Remove or fix identified modules.
2. For orphaned Dynamic Input chains referencing removed attributes: replace the entire input with the appropriate direct value or Dynamic Input.
3. Remove orphaned User Parameters that are no longer referenced.
4. Save the asset.

## Step 5 -- Report
Summarize every change made and why. Note anything that was intentionally left in place and why.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraRendererSetupSkill::UNiagaraRendererSetupSkill()
{
	Description = TEXT("Configuration rules for Niagara Sprite, Ribbon, and Mesh Renderers, including the three hard dependencies a flipbook-material Sprite Renderer needs (SubImageSize, Sub UV Animation module, Sprite Renderer Info binding). Consult when adding or editing any Niagara renderer, especially when the material uses a flipbook / SubUV texture.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Renderer Setup

- Consider whether setting a new material better achieves the desired look.
- Most renderers support Material User Parameter bindings, which override any directly set material.
- Many materials use flipbook textures -- configure SubUV correctly when using them.

**CRITICAL -- SubUV Hard Dependencies (all three required when using a flipbook material):**
1. Set the renderer's `SubImageSize` to match the flipbook grid (e.g. 8x8). Never leave at (1,1).
2. Add a **Sub UV Animation** module to Particle Update.
3. Set the Sprite Renderer property on Sprite Renderer Info Data Interfaces / Parameters.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraHLSLSkill::UNiagaraHLSLSkill()
{
	Description = TEXT("Constraints on HLSL Expression Stack Inputs (single-rvalue form, CPU VM function restrictions, scope-visibility rules) and the `Particles.<ModuleName>.<Attribute>` namespace format for Linked inputs. Consult when writing an HLSL input or linking to a module's published attribute.");
	Instructions = TEXT(R"NGSKILL(
# Niagara HLSL and Linked Attributes

## HLSL Expressions

- Must be a single rvalue expression of the correct type. No variable declarations or `return`.
- CPU VM is not fully HLSL-compliant: no `smoothstep`. Simple math and `sin` / `cos` / `rcp` are fine.
- Can reference variables in the current scope and above (e.g. Particle scripts can read `Emitter.Age`, but Emitter scripts cannot read `Particles.NormalizedAge`).

## Module Namespace in Linked Attributes

Use the module's **actual instance name** (as shown in topology) as the namespace -- not `MODULE`.

Format: `Particles.<ModuleName>.<AttributeName>`

- Correct: `Particles.StaticMeshLocation.SampledNormal`
- Incorrect: `Particles.Module.SampledNormal`

If unsure of the correct name, inspect an existing linked input in the same system.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraBlueprintInteropSkill::UNiagaraBlueprintInteropSkill()
{
	Description = TEXT("Rules for bridging Blueprint with Niagara: disambiguating BP variables from Niagara User Parameters, the Int32-function trick for enum SetVariables, and the User.-prefix pitfall in Set Niagara Variable Blueprint nodes. Consult any time a Blueprint reads or writes a Niagara parameter.");
	Instructions = TEXT(R"NGSKILL(
# Blueprint / Niagara Interop

- If a variable could be either a Blueprint variable or a Niagara User Parameter, ask for clarification.
- For SetVariables nodes with Enum types, use the **Int32 function** and wire the enum in directly -- Niagara handles internal conversion.
- For Set Niagara Variable Blueprint nodes, do not include `User.` when setting user parameters to be modified. e.g. use **Color** NOT User.Color
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
}

UNiagaraCoordinateSpacesSkill::UNiagaraCoordinateSpacesSkill()
{
	Description = TEXT("Rules for Niagara coordinate spaces (Local, World, Simulation), module-level space overrides (Gravity defaulting to World, Add Velocity to Local), and the Position-vs-Vector rule for Large World Coordinate (LWC) compliance. Consult for any effect attached to a moving object, environmental effect, or when particle positions or transforms look wrong.");
	Instructions = TEXT(R"NGSKILL(
Defines the coordinate system for particle simulations, dictating how positions and transforms are interpreted.

* **Local Space:** Particles are relative to the Niagara system origin, inheriting its movement and rotation. Best for effects attached to moving objects.
* **World Space:** Particles use absolute world coordinates, remaining fixed regardless of system movement. Best for environmental effects like smoke or trails.
* **Simulation Space:** A context-dependent setting that toggles between World and Local based on the emitter's **Local Space** flag.

#### Key Logic
* **Local:** Inherits system transforms.
* **World:** Isolates particles from system movement.
* **Simulation:** Respects the emitter-level Local Space override.

#### Module Interactions
Modules can operate in independent spaces:
Example 1: **Gravity** defaults to **World Space** (defined by Coordinate Space input), allowing particles in a **Local** emitter to fall toward the ground naturally regardless of the system's orientation.
Example 2: **Add Velocity** defaults to **Local Space** (defined by Rotation Coordinate input), conforming velocity to the system's orientation regardless of the emitter's Local Space setting.

> **Position types are special.** Maintain **Position** data types to ensure **Large World Coordinate (LWC)** compliance. Do not convert to **Vector** unless no other option exists.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraLeaderTrailSkill::UNiagaraLeaderTrailSkill()
{
	Description = TEXT("The two-emitter architecture for any Niagara effect described as 'a trail that follows a point' -- projectile wakes, orbital tendrils, ribbon / sprite / mesh debris trails. Consult when the user asks for a trail, wake, or tendril, or any effect where one particle defines the path and others spawn from it. Covers the eight critical rules that prevent trail artifacts.");
	Instructions = TEXT(R"NGSKILL(
# Skill: Lead + Trail Setup

## Purpose

Defines the correct Niagara architecture for any effect where trail particles follow a moving lead particle. This covers ribbon trails, sprite trails, mesh debris trails, projectile wakes, orbital tendrils, or any effect described as "a trail that follows a point."

The correct approach always requires **two emitters** when the trail spawns from a simulated lead particle's position.

> **Exception:** A single emitter with a ribbon renderer attached to a moving actor produces a simple trail without a second emitter. This skill targets the more complex case where a lead particle defines the path and trail particles are spawned from it.

---

## Core Architecture: Two Emitters

Both emitters must use the **same Sim Target**. CPU is more stable for ribbons. Default to CPU unless particle counts justify GPU.

### Emitter 1 -- Lead Particle

Long-lived (or looping) particles that defines the path. They are **never rendered directly** -- their sole purpose is to provide position data for the trail emitter to sample.

**Properties:**
1. *(Optional, multi ribbon trails)* **Requires Persistent IDs** : `True` - Necessary for ribbon IDs to be transfered to trail particles.

**Emitter Update:**
1. **EmitterState** -- modern lifecycle module. Do NOT use the deprecated `EmitterLifeCycle`.
2. **SpawnBurst_Instantaneous** -- Spawn Count: The total number of trails required. Default to `1` if not specified.

**Particle Spawn:**
1. **InitializeParticle (V2)** -- unified initialization module.
   - Lifetime: long enough to cover the desired trail length. Mental model: trail-particle lifetime x number of visible trail segments.
   - Position Mode: suit the effect (Simulation Position with offset, linked to an emitter attribute, etc.).
   - If the system uses a ribbon trail: leave Ribbon Width Mode, Ribbon Facing Mode, Ribbon Twist Mode all `Unset` -- this emitter does not render.

**Particle Update:**
1. **ParticleState** -- kills the particle when its lifetime elapses.
2. Movement/position logic for the specific effect (RotateAroundPoint, velocity, forces, etc.). This is where the lead particle's path is defined.

---

### Emitter 2 -- Trail

Continuously spawns short-lived particles at the lead particle's current position. These particles form the visible trail via whichever renderer the effect requires.

**Emitter Update:**
1. **EmitterState**
2. **SpawnParticlesFromOtherEmitter**
   - Attribute Reader binding: set `EmitterBinding.bindingMode` to `"Other"` and `EmitterBinding.emitterName` to the **exact** name of the lead emitter (case-sensitive). Mismatched names = no trail particles.
   - Spawn Rate: tune for trail density (e.g. 50-100 for ribbons; lower for sprite/mesh trails where overlap is acceptable).
   - Calculate Spawn Rate Per Particle: `true`
   - Spawning Enabled: `true`
   - Minimum Age Spawn Threshold: ~`0.333` -- prevents spawning on the lead's first frame, which causes an artifact spike at the system origin.
   - Maximum Age Spawn Threshold: `1.0`

**Particle Spawn:**
1. **InitializeParticle (V2)**
   - Lifetime: short (e.g. 0.5-2.0 s). Shorter = tighter/shorter trail.
   - Position Mode: `Simulation Position` (overridden by SampleParticlesFromOtherEmitter below).
   - **Ribbon trails:** set Ribbon Width Mode to `Direct Set` with a base width. Leave other ribbon modes `Unset` unless required.
   - **Sprite trails:** set Sprite Size Mode. Consider enabling Sub-UV if using a flipbook.
   - **Mesh trails:** set Mesh to the desired static mesh. Scale as needed.
2. **SampleParticlesFromOtherEmitter**
   - Emitter Sampling Mode: `Sequential`
   - Position Sampling: `Apply to Attribute` -- copies the lead particle's world position onto each new trail particle.
   - *(Optional, ribbon trails)* Particle ID Sampling: `Apply Sampled ID as Ribbon ID` - ensures multiple ribbons are separate and follow a single leader.
   - All other sampling modes (Velocity, Color, Age, Lifetime, etc.): `Disabled` unless the effect needs them. Enabling Velocity sampling is useful for sprite/mesh trails that should inherit the lead's momentum.

**Particle Update:**
1. **ParticleState**
2. **SolveForcesAndVelocity** -- required dependency when using SampleParticlesFromOtherEmitter or any force module. Place after all force modules.
3. *(Optional, ribbon trails)* **ScaleRibbonWidth** -- taper the ribbon over the trail particle's lifetime. Drive `Ribbon Width Scale` with a FloatFromCurve Dynamic Input linked to `Particles.NormalizedAge`. A linear (0,1)->(1,0) curve produces a clean taper to zero at the tail.
4. *(Optional, sprite/mesh trails)* **ScaleColor** / **ScaleSpriteSize** / **ScaleMeshSize** -- fade or shrink trail particles over lifetime using the same FloatFromCurve approach for smooth falloff.

---

## Renderer Configuration

Only the **trail emitter** has an enabled renderer. The lead emitter should have no enabled renderers.

### Ribbon Trail
- **Ribbon Renderer** -- FacingMode: `Screen`.
- Disable any leftover Sprite Renderer from templates.

### Sprite Trail
- **Sprite Renderer** -- Alignment and Facing modes to taste. Sort Mode: `SortByAge` or `SortByDistance` for correct blending of overlapping translucent sprites.
- Consider enabling **Cutout Texture** on the sprite material to reduce overdraw.

### Mesh Trail
- **Mesh Renderer** -- Enable **Per-Particle Frustum Culling** and **Distance Culling** for performance.
- Align mesh orientation to velocity if the trail needs directionality (bind Mesh Orientation to a normalized velocity vector).

### Mixed Trail
- Multiple renderers on the same trail emitter are valid. A ribbon + sprite combination (ribbon for the core, sprites for secondary sparks) is a common pattern.

---

## Bounds

- **Lead emitter:** Fixed bounds are acceptable since there is only one particle.
- **Trail emitter:** Dynamic bounds are acceptable since particle count varies. For high-performance scenarios, use Fixed bounds sized to the maximum expected trail extent.

---

## Critical Rules

1. **Two emitters for lead+trail.** A single emitter with a ribbon renderer renders every particle as one continuous ribbon -- there is no way to separate "lead" from "trail."

2. **Attribute Reader binding must name the lead emitter exactly.** The `emitterName` string is case-sensitive. Mismatches silently produce zero trail particles.

3. **Use modern modules.** `EmitterState` (not `EmitterLifeCycle`) and `InitializeParticle V2` (not `InitializeRibbon` or the non-V2 `InitializeParticle`).

4. **Minimum Age Spawn Threshold (~0.333) on SpawnParticlesFromOtherEmitter.** Without it, trail particles spawn at the system origin on frame 0 before the lead has moved, creating an artifact.

5. **Taper/fade modules belong in the trail emitter's Particle Update.** Use dedicated modules (ScaleRibbonWidth, ScaleColor, ScaleSpriteSize) with FloatFromCurve rather than HLSL expressions inside InitializeParticle for readability.

6. **Lead particle lifetime >= trail duration.** If the lead dies before trail particles expire, the trail vanishes prematurely.

7. **Same Sim Target.** The Attribute Reader requires both emitters share CPU or GPU simulation. Mixing targets causes the reader to fail silently.

8. **Trail parameters should be sampled from the leader.** Parameters specified per trail/ribbon should be defined on the leader emitter and sampled on the trail emitter. Color is the perfect example.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
}

UNiagaraPerformanceSkill::UNiagaraPerformanceSkill()
{
	Description = TEXT("Niagara performance optimization: System Foundation settings, stateful vs. stateless emitters, the 100-particle CPU/GPU threshold, renderer culling, Effect Types, pooling, FX budgets, and asset hygiene. Consult whenever performance, hitching, frame budget, scalability, platform tiers, or FX memory are relevant, and by default when creating a new Niagara System.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Optimization Guide

## System Foundation & Performance Initialization

Foundational settings govern how Niagara interacts with the engine tick group and visibility manager. Misconfiguration creates fixed overhead regardless of particle count.

**Require Current Frame Data** -- Disable (System Properties > Advanced) for non-moving or statically attached systems. Permits earlier tick starts, spreading CPU load. Side-effect: visible lag between effect and source. Enable for high-speed gameplay elements (projectiles, muzzle-flashes) that must track a moving socket.

**Trim Attributes** -- Keep enabled. Compiler-level stripping of unused particle attributes reduces memory footprint and improves cache locality.

**Initial Owner Velocity from Actor** -- Disable when the system is not attached to a moving object to reduce game-thread dependencies.

**Bounds:**
- *Fixed* -- High performance; eliminates per-frame CPU recalculation. Caution: oversized fixed bounds on small fast-moving effects (bullet tracers) keep systems "relevant" when off-screen, wasting cycles.
- *Dynamic* -- Use only when scale varies wildly.
- CVars:
  - `fx.Niagara.EmitterBounds.DynamicSnapValue` -- Stabilizes dynamic bounds by suppressing tiny recalculation triggers.
  - `fx.Niagara.EmitterBounds.DynamicExpandMultiplier` -- Scales growth rate to account for inter-frame movement.
  - `fx.Niagara.EmitterBounds.FixedExpandMultiplier` -- Applies a safety margin so fast particles don't flicker at volume edges.

**Initial Streaming Bounds** -- Set a volume covering the initial spawn area so the renderer registers the system immediately on activation, before dynamic bounds are calculated.

---

## Emitter Architecture: Stateful, Stateless & Stacking

The Niagara VM runs scripts on the CPU for game-thread interaction, incurring fixed overhead per emitter. Architecture choices directly determine total VM instructions per frame.

**Stateless (Lightweight) Emitters** -- Bypass the Niagara VM entirely. A system composed only of stateless emitters with "System State" disabled and an empty "System Update" script approaches Static Mesh cost.

**Stateful Emitters** -- Required for world-space particles, complex logic, or data-interface interactions.

**Emitter Stacking** -- Consolidation is the primary method to reduce VM overhead. Use a single emitter with multiple renderers to share simulation logic across visual components.

**Spawn Index Consolidation** -- Group particles within one emitter using "Spawn Index." Example: replace four character-trail emitters with one emitter sampling four bone/socket locations, selecting distinct transform data via index.

**Inter-Particle Communication** -- Use the **Attribute Reader** data interface instead of Events (Spawn/Sample From Other Emitter). Significantly more performant for cross-particle/emitter data reads.

---

## Simulation Targets: CPU vs. GPU

Choosing a simulation target balances GPU parallelization against CPU granularity, governed by platform thermal and memory headroom.

**The 100-Particle Threshold** -- Emitters exceeding ~100 particles should transition to GPU simulation to leverage parallel hardware.

**SIMD Architecture** -- The Niagara VM mimics SIMD (Single Instruction, Multiple Data) logic, allowing scripts to run on both CPU and GPU. The GPU benefits most from this parallelization.

**GPU Granularity** -- GPU resources are not infinitely divisible. On many architectures, simulating 1 particle consumes the same wave/warp resources as 64.

**Platform Considerations** -- Mobile/Switch projects are typically GPU-bound; keep simple simulations on CPU to preserve GPU headroom. CPU-bound PC projects benefit from offloading even low-count simulations to GPU.
)NGSKILL")
		TEXT(R"NGSKILL(
---

## Renderer Optimization & Visual Modules

The renderer is the final gate for GPU performance, primarily impacting overdraw, instruction count, and index buffer usage.

**Sprite Renderer:**
- *Cutout Textures* -- Mandatory for reducing transparent-area overdraw.
- *Distance Culling* -- Hard distance thresholds to kill render calls for distant, sub-pixel effects.

**Mesh Renderer** -- Enable **Per-Particle Frustum Culling** and **Distance Culling** to avoid processing particles outside the view cone.

**Ribbon Renderer** -- Historically expensive. Disable "Ribbon Tessellation" unless high-fidelity curves are visually required.

**Decal & Light Renderers** -- Built-in Niagara alternatives to spawning separate Actors. Constraint: light renderers do not cast shadows; disable on low-tier platforms. Always pair with corresponding "Decal/Light Attribute" modules.

**Sorting** -- Defaults to GPU. Adds significant GPU overhead and extra index-buffer memory, often degrading draw performance.

---

## Scalability Management & Resource Hygiene

Effect Types and Scalability Modes provide the high-level framework for maintaining frame rates across hardware tiers.

### Effect Types & Culling

**Significance Managers** -- Effect Types apply global culling/behavior rules to all implementing systems.
- *Distance Culling* -- Stop ticking particle systems beyond a set player distance.
- *Instance Count Limits* -- Cap max active systems per-system or per-Effect Type.
- *Visibility Culling* -- Disable off-screen systems. Use instant culling for fire-and-forget effects (impacts); add delay for looping effects to prevent pop-in/out.
- *Cull Proxy Mode* -- Reuse an already-simulated effect (e.g., copy a torch fire) to save tick cost (still incurs render cost).

### Scalability Settings

- *Emitter Scalability* -- Set mode to "Self" to cull individual emitters independently (e.g., cull embers at distance, keep main fire/smoke).
- *Spawn Rate Modifiers* -- Reduce spawn % by quality level (e.g., 50% on Low).
- *Platform Overrides* -- Disable emitters or override scalability for lower-end platforms (e.g., Switch).

### Pooling

Pool deactivated systems in memory instead of destroying them (avoids GC). Best for frequently spawned/removed, moderate-volume effects. Use auto-release for fire-and-forget; manual release for gameplay-duration effects (e.g., character on fire).

### FX Budgets

- *Dynamic Throttling* -- Limit cull distances, instance counts, and spawn rates against a performance budget.
- *Global Budget Limits* -- Auto-disable non-critical effects (footsteps) when budget exceeds thresholds (e.g., 50%/100%) during heavy combat.
- *Decay Rate* -- Slow budget recovery after spikes to prevent rapid spawn/cull oscillation.

### Asset & Architectural Changes

- *Lightweight Emitters* -- Bypass Niagara VM overhead for simple effects (footsteps); massively reduces Game Thread, Render Thread, and memory cost. Disable system state for further gains.
- *Data Channels* -- Aggregate high-volume effects (muzzle flashes, bullet hits, tracers) into a single system. A centralized system listens via Data Channel Island grid and spawns on demand, saving significant Game Thread ms.

### User Parameter Hygiene

- Delete parameters with `0|0` reads/writes (check by selecting the System Node and all emitters).
- **Bitmasks:** A Bool costs the same as a Float/Int. Consolidate multiple Bools into a single Bitmask to save memory.

### Mesh Asset Hygiene

1. Remove collisions from the static mesh asset.
2. Disable "Cast Shadow" on the LOD (especially for transparent materials).
3. Set "Distance Field Resolution Scale" to 0.0.
4. Strip unnecessary UV channels.

### Burst Management

Avoid massive single-frame spawns. Spread large particle counts across multiple frames to prevent CPU hitches.

---

## Performance Mode

Enable **Performance Mode** in the Niagara Editor to preview release-tier performance. This triggers:

1. **Bake Rapid Iteration Parameters** -- Flattens values, removing dynamic calculation overhead.
2. **Trim Attributes** -- Finalizes stripping of unused data.
3. **Disable Debug Switches** -- Purges development logic from the simulation.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
