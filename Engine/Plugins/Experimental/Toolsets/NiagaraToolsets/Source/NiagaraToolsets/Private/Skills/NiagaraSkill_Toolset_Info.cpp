// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Toolset_Info.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Toolset_Info)

UNiagaraSkill_Toolset_Info::UNiagaraSkill_Toolset_Info()
{
	Description = TEXT("Overview of the Niagara Info toolset — read-only asset discovery and enum lookups. Consult before calling any Info tool, before any task that begins with \"find me an asset…\", \"where do I find…\", or \"what values can this enum take…\", and any time the agent needs to determine search scope before acting through the editing toolsets. Includes the mandatory `FindNiagaraScripts` visibilities filter rule.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Info Toolset Overview

This toolset is read-only. Use it to gather context before acting via the editing toolsets.

- **Enum lookup** — when the user mentions an enum value but the exact name or full set of options is uncertain, call the enum-info tool first. The returned JSON includes the enum's name, each entry's value, display name, and tooltip.
- **Asset discovery** — when a task needs to locate Niagara content (templates, modules, dynamic inputs, etc.), call the asset discovery tool to retrieve the configured discovery groups and their search paths. Use those paths as the search scope; do not invent paths.

## When to call

- At the start of a task that needs to find assets or modules. Discover first, then act.
- When asked "what's available?" or "where do I find…?" — the Info tools answer without modifying anything.

## Avoid

- Calling Info tools repeatedly within a single task. Results are stable across the task; cache and reuse.
- Using Info to perform edits. Mutations belong to the editing toolsets.

---

## `FindNiagaraScripts` visibilities filter

When calling `FindNiagaraScripts`, always pass an empty array or `["Library"]` for the `visibilities` parameter. **Never pass `"Unexposed"` or `"Hidden"` unless the user has explicitly requested a hidden or unexposed script.** This filter is the only thing keeping deprecated and internal-only scripts out of search results — passing the wider visibilities by default reintroduces them and they will get picked.

This rule pairs with the Niagara Authoring Rules skill's "Never use Hidden or Unexposed scripts" rule — the visibilities filter is how that rule is enforced at the search layer.

---

## Related skills

- **Niagara Fundamentals** — core Niagara vocabulary; useful background when interpreting enum entries or asset paths.
- **Niagara Authoring Rules** — the underlying rule against using Hidden / Unexposed scripts that this skill's visibilities filter enforces.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
