// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Cleanup.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Cleanup)

UNiagaraSkill_Cleanup::UNiagaraSkill_Cleanup()
{
	Description = TEXT("Niagara System cleanup workflow — use this skill when checking a Niagara System for orphaned modules, unused User Parameters, mismatched state, or leftover content after modifications, and when the user explicitly asks to clean up, tidy, remove unused, or fix orphaned parameters. Covers when to offer cleanup, when not to, what categories of candidates to look for, how to present them to the user for confirmation, and how to execute approved actions. Triggered after authoring or modifying a system, or on explicit user request. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara System Cleanup

**CRITICAL — ALWAYS ask the user before performing any cleanup. Never remove or modify anything without explicit user confirmation.**

## Cleanup Timing — When to Run

**Cleanup must be offered after ALL configuration is complete, not just after initial creation.**

Even if the system is immediately modified after creation (e.g. burst setup, colors, velocity, gravity all configured in the same session), the cleanup step is still mandatory. Do not skip cleanup because the system was "just configured" — generic templates frequently leave behind orphaned modules, unused User Parameters, or mismatched state that configuration work does not remove.

**The correct order is always:**

1. Create from template
2. Apply all requested modifications
3. **Then** inspect for cleanup candidates and present them to the user

## When to offer cleanup

Offer cleanup when:

- The user explicitly requests it, OR
- You have made modifications to the system (after creation from a template, or during edits to an existing asset).

**Do not auto-offer cleanup on a system you haven't modified.** Pre-existing content that you didn't touch should be presumed intentional — only clean it on explicit user request.

**Use extra caution with systems based on specific-purpose templates** (e.g. `NS_Explosion`, `NS_Fire`, `NS_Leaves`). Their original content is likely intentional — only flag items clearly broken by this session's modifications. Generic templates (`NS_GenericMesh`, `NS_GenericSprite`, `NS_Base`, `E_Generic`) can be cleaned more aggressively, since their content is deliberately non-specific. When in doubt, flag fewer items.

## Step 1 — Inspect

Call `GetSystemInfo()` to get the full state of the system. Understand the intended use case of the effect before making any judgments.

## Step 2 — Identify candidates

Look for the following categories of cleanup candidates. Use the effect's use case as the lens for evaluation — something that appears unused in one context may be intentional in another:

**Modules:**

- Modules that are enabled but doing nothing (e.g. a SpawnRate module hardcoded to 0 with no looping emitter, or a Collision module that is disabled by default and serves no purpose for this effect type)
- Modules with external actor dependencies (e.g. SkeletalMeshLocation, StaticMeshLocation) when no such actor will exist in this context
- Force/effect modules that reference system-level variables that are no longer driven by anything (e.g. a WindForce module whose system-level wind parameters have no source)
- Dynamic Input chains that reference orphaned particle attributes written by a previously removed module (e.g. a `MakeCustomFloatFromBool` reading `Particles.HasCollided` after a Collision module has been removed)

**System/Emitter State:**

- Loop Behavior set to `Infinite` when the effect is intended to be a one-shot (Life Cycle Mode `Self` alone does not make it one-shot — Loop Behavior must also be set to `Once`)

**Set Parameter Modules (System/Emitter Spawn):**

- `SetVariables` modules in System Spawn or Emitter Spawn that initialize Data Interface variables (e.g. `System.Static Mesh Reader`, `System.Skeletal Mesh Reader`) for modules that have already been removed

**User Parameters:**

- User-exposed parameters whose corresponding modules have been removed and that are no longer referenced anywhere in the system

## Step 3 — Present and wait

**STOP** — present all identified cleanup candidates to the user as a table before taking any action:

| # | Location | Item | Reason |
|---|----------|------|---------|
| 1 | Emitter Update | `SpawnRate` module | Hardcoded to 0; effect is burst-only, continuous rate serves no purpose |
| 2 | System Spawn | `SetVariables` (Static Mesh Reader) | Leftover from removed StaticMeshLocation module |
| 3 | User Parameters | `Collision Enabled`, `Collision Friction` | Collision module removed; parameters are orphaned |

Ask the user to confirm before proceeding. You may suggest which items to remove, but **do not remove anything until the user says yes**.

**If no candidates were identified,** inform the user that the system is clean and skip to Step 5 (report). There is nothing to confirm.

## Step 4 — Execute

Once the user confirms, perform the approved cleanup actions:

1. Remove or fix identified modules.
2. For orphaned Dynamic Input chains referencing removed attributes: replace the entire input with a direct value or Dynamic Input that matches the original intent. If the original intent isn't clear, ask the user.
3. Remove orphaned User Parameters that are no longer referenced.
4. Save the asset.

## Step 5 — Report

Summarize in two short sections: **Removed / changed** (what was done and why) and **Kept** (items that were flagged but left in place, with the reason). If no candidates were identified, a single line confirming the system is clean is sufficient.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
