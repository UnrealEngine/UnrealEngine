// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Templates.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Templates)

UNiagaraSkill_Templates::UNiagaraSkill_Templates()
{
	Description = TEXT("Procedures for creating and modifying Niagara assets — mandatory template search before any asset is created or modified, including default search-path coverage, present-and-STOP discipline, and the create / modify workflows. Load when authoring or modifying a Niagara System or Emitter. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Templates

## Templates — Creating New Assets

**Template selection is MANDATORY before creating any asset.**

1. **Determine search scope.** If the user named a folder, search only there. Otherwise search every default path: `/Game/Effects`, `/Game/FX`, `/Game/VFX`, `/Game/NiagaraExamplesPack`, `/Niagara/DefaultAssets/Templates`, `/NiagaraExamplesPack`, `/NiagaraToolsets/Templates`. Search all of them, even if earlier paths return results.
2. **Read template descriptions** via `TemplateAssetDescription` (`GetSystemData` for Systems, `GetEmitterData` for Emitters).
3. **Present and wait.** **STOP** — show the found templates as a numbered table and wait for the user to choose. **STOP** even if the choice seems unambiguous.

   | # | Name | Type | Path |
   |---|------|------|------|
   | 1 | `NS_Explosion` | System | `/NiagaraExamplesPack/FX_Explosions/` |
   | 2 | `E_SpawnFromMesh` | Emitter | `/NiagaraToolsets/Templates/` |

   If no templates are found, inform the user and stop. Do not create without a template.
4. **Create.** System template → `CreateNiagaraSystem`. Emitter template → empty system + `AddEmitter`. After creating, **STOP** and ask if further modification is needed.

---

## Templates — Modifying Existing Assets

Always search for templates before modifying. Best-effort — if no template fits, proceed guided by the target's current structure and the user's request.

1. **Search and read template descriptions** — same scope and procedure as Creating, Steps 1–2 above.
2. **Inspect template structure.** `GetSystemInfo()` on relevant templates to learn the right module choices, ordering, and inputs.
3. **Read the target's own description** before altering it. The asset's `TemplateAssetDescription` (or System / Emitter description field) often carries intent that constrains how the modification should proceed.
4. **Present plan and wait.** **STOP** — show any reference templates being used (or note none) and the specific changes (modules to add/remove/reconfigure, inputs to set). Wait for user confirmation.
5. **Apply** the change, using the template as the reference pattern when one was found.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
