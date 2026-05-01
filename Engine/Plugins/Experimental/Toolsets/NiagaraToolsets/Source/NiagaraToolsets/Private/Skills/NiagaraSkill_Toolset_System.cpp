// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Toolset_System.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Toolset_System)

UNiagaraSkill_Toolset_System::UNiagaraSkill_Toolset_System()
{
	Description = TEXT("Overview of the Niagara System toolset — the Schema / Topology / Data three-layer model, the GetSystemInfo-first workflow, the structural-change refresh rule, and the diagnostic tools (`GetSystemCompileState`, `GetStackIssues`, `ApplyStackIssueFix`). Consult before the first tool call on any Niagara System and any time the agent needs to choose between `GetSystemInfo`, a targeted layer fetch, or trusting previously-fetched data.");
	Instructions = TEXT(R"NGSKILL(
# Niagara System Toolset Workflow

Tool access to Niagara Systems is split into three data layers:

1. **Schema** — Asset metadata. Changes rarely; call infrequently.
2. **Topology** — Emitter / script / module arrangement. Refresh after structural changes.
3. **Data** — Actual property and Stack Input values.

## Starting a Task

Start every task with the toolset's composite system-inspection call (currently `GetSystemInfo()`) to pull full Topology and Data in one shot. **Schemas are not included** — fetch them separately on demand via the per-layer schema queries (currently `GetSystemSchema` / `GetEmitterSchema` / `GetModuleSchema` / `GetRendererSchema` / `GetDataInterfaceSchema` / `GetStackInputSchema`) when you need to know what properties or inputs an asset class exposes. From there:

- Use `SetStackInputData` / `GetStackInputData` for most edits. These are the highest-bandwidth operations and what you will call most often.
- Refresh individual Topology layers only when a structural change has occurred (module added/removed, emitter added/removed, renderer added/removed). The toolset exposes targeted topology refreshers at the system, emitter, script-stack, module, and stack-input levels (currently `GetSystemTopology` / `GetEmitterTopology` / `GetScriptStackTopology` / `GetModuleTopology` / `GetStackInputTopology`) — pick the smallest scope that covers the change. Schemas rarely change and are fetched on demand, not as part of structural refresh.
- Do not re-fetch data you already have from the composite inspection call; it is authoritative until you mutate the system.

## When Structure Changes

After any `AddEmitter`, `AddModule`, `AddRenderer`, `RemoveModule`, `RemoveEmitter`, or similar structural mutation, the cached Topology is stale. Re-fetch just the affected layer (e.g. `GetSystemTopology` or `GetEmitterTopology`) rather than calling `GetSystemInfo()` again.

## Diagnostics

Compile state and stack-validator issues are not part of the composite-inspection call. The toolset's three diagnostic operations are async and compile-aware — they wait for any in-flight compile to settle before returning (currently controlled by `NiagaraToolset.CompileWaitTimeoutSeconds`, default 120s), so post-mutation diagnostics reflect the system's settled state.

- **`GetSystemCompileState(System)`** — aggregate and per-script compile state. Check `bHasErrors` / `bHasWarnings`; per-script `CompileEvents` carry the detailed messages.
- **`GetStackIssues(System)`** — all stack validator issues. Dismissed issues are included (`bIsDismissed = true`). Only Fix-style fixes can be applied programmatically.
- **`ApplyStackIssueFix(System, IssueId, FixId)`** — apply a Fix-style fix. Returns the post-fix stack state, so no follow-up `GetStackIssues` is needed. Undoable. If the `IssueId` / `FixId` pair is ambiguous, refresh via `GetStackIssues` and retry.

---

## Related skills

- **Niagara Fundamentals** — core Niagara vocabulary and the architectural baseline.
- **Niagara Authoring Rules** — universal authoring rules (script ordering, lifecycle, sim-target compatibility, module conventions).
- **Niagara Templates** — mandatory template search before creating a new System or Emitter.
- **Niagara Cleanup** — post-configuration cleanup pass.
- **Niagara Renderers** — adding or editing renderers.
- **Niagara HLSL** — HLSL Stack Inputs and CPU/GPU compatibility.
- **Niagara Coordinate Spaces** — Local / World / Simulation space rules and LWC Position compliance.
- **Niagara Lead + Trail Setup** — two-emitter architecture for trails, wakes, tendrils.
- **Niagara Performance and Optimizations** — performance optimization, scalability, and budgets.
- **Niagara Reference** — particle scale and velocity reference tables.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
