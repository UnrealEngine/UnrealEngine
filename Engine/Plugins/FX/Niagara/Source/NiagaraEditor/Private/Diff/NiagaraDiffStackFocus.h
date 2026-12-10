// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"

class FNiagaraEmitterHandleViewModel;
class FNiagaraSystemViewModel;
class UNiagaraStackEntry;
class UNiagaraSystem;
struct FNiagaraDiffEntry;

/** Stack sections that hold properties rather than modules. */
enum class ENiagaraDiffStackSection : uint8
{
	None,
	SystemProperties,
	UserParameters,
	EmitterProperties,
	EventHandler,
	SimulationStage,
};

/** Where to scroll a diff stack pane; names are fallbacks for items matched by name rather than id. */
struct FNiagaraDiffStackFocus
{
	FGuid EmitterHandleId;
	FString EmitterName;
	FGuid ModuleNodeGuid;
	FString ModuleName;
	FGuid RendererMergeId;
	FString InputName;
	ENiagaraDiffStackSection Section = ENiagaraDiffStackSection::None;
	FGuid SectionUsageId;

	/** Top-level property display name for property changes, e.g. "Warmup Time". */
	FString PropertyName;
	bool bTargetsSystem = false;

	bool IsEmpty() const { return !bTargetsSystem && !EmitterHandleId.IsValid() && EmitterName.IsEmpty(); }
	FString ToString() const;
};

namespace UE::Niagara::Diff
{
	/** View model for one side of a diff. Not data-processing-only, since that skips the property rows the stack shows. */
	TSharedRef<FNiagaraSystemViewModel> CreateDiffSystemViewModel(UNiagaraSystem& System, bool bIsReadOnly = true);

	/** Builds the focus for a diff entry from it and its ancestors, given as root-first. */
	FNiagaraDiffStackFocus MakeStackFocus(TConstArrayView<const FNiagaraDiffEntry*> RootFirstChain);

	/** Matched by id, then by name. */
	TSharedPtr<FNiagaraEmitterHandleViewModel> FindFocusEmitterHandle(FNiagaraSystemViewModel& SystemViewModel, const FNiagaraDiffStackFocus& Focus);

	/** Root entry of the emitter or system stack the focus belongs to, or null if it can't be found. */
	UNiagaraStackEntry* FindFocusOwnerRoot(FNiagaraSystemViewModel& SystemViewModel, const FNiagaraDiffStackFocus& Focus);

	/** Closest matching row under the owner root: input, then module or renderer; null if nothing more specific than the root matches. */
	UNiagaraStackEntry* FindFocusRow(UNiagaraStackEntry& OwnerRoot, const FNiagaraDiffStackFocus& Focus);

	/** True if any row under Root shows Name, used to tell hidden inputs from lookup misses. */
	bool HasRowNamed(UNiagaraStackEntry& Root, const FString& Name);
}
