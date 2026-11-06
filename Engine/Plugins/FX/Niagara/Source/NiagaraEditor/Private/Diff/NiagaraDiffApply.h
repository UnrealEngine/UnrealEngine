// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FNiagaraSystemViewModel;
class UNiagaraScript;
class UNiagaraSystem;
struct FNiagaraDiffEntry;

namespace UE::Niagara::Diff
{
	/** The two systems a diff was made from, and which of them takes values from the other. */
	struct FDiffApplyContext
	{
		UNiagaraSystem* OldSystem = nullptr;
		UNiagaraSystem* NewSystem = nullptr;

		/** True when the new side takes the old side's values, e.g. reverting unsaved changes. */
		bool bApplyToNew = true;

		/** Target scratch pads whose contents were replaced, which an open editor's copies have to be rebuilt from again when the take is undone or redone. */
		TArray<TWeakObjectPtr<UNiagaraScript>> ReplacedScratchPads;

		/** Emitters copied into the target, whose event sources are checked once every change has been taken, as a generator may be copied after its receiver. */
		TArray<FGuid> CopiedEmitterHandleIds;

		UNiagaraSystem& GetSource() const { return bApplyToNew ? *OldSystem : *NewSystem; }
		UNiagaraSystem& GetTarget() const { return bApplyToNew ? *NewSystem : *OldSystem; }

		/** Stack edits go through view models: the open editor's for the target when there is one, so it stays in sync. Made on first use and kept for later applies. */
		FNiagaraSystemViewModel& GetSourceViewModel();
		FNiagaraSystemViewModel& GetTargetViewModel();

		/** After adding, removing or moving stack items, so the target's stack is rebuilt before it's next used. */
		void MarkTargetStacksChanged() { bTargetStacksChanged = true; }

		~FDiffApplyContext();

	private:
		TSharedPtr<FNiagaraSystemViewModel> SourceViewModel;
		TSharedPtr<FNiagaraSystemViewModel> TargetViewModel;
		bool bOwnsTargetViewModel = false;
		bool bTargetStacksChanged = false;
	};

	/** Index into the root-first chain of the entry its leaf is applied through, e.g. the module input holding a change inside one of its dynamic inputs; INDEX_NONE with a reason if it can't be applied. */
	int32 FindApplyEntry(TConstArrayView<const FNiagaraDiffEntry*> RootFirstChain, FText& OutReason);

	/** Makes the target match the source for the chain's leaf, through the entry FindApplyEntry picks. Callers own the transaction and the re-diff, and skip leaves sharing an apply entry already taken. */
	bool ApplyChange(TConstArrayView<const FNiagaraDiffEntry*> RootFirstChain, FDiffApplyContext& Context, FText& OutError);

	/** Takes every supported change at or below each chain's last entry, each apply entry once and in an order that rebuilds the source's lists; returns how many were taken. Callers own the transaction and the re-diff. */
	int32 ApplyChanges(TConstArrayView<TArray<const FNiagaraDiffEntry*>> RootFirstChains, FDiffApplyContext& Context, TArray<FText>& OutErrors);

	/** Whether ApplyChanges would take anything, with the reason when it wouldn't. */
	bool CanApplyChanges(TConstArrayView<const FNiagaraDiffEntry*> RootFirstChain, FText& OutReason);

	/** Rebuilds the open editor's edit copies of the system's scratch pads, which don't follow changes made outside the editor; copies with unapplied edits are kept. */
	void ResetOpenScratchPads(UNiagaraSystem& System, TConstArrayView<TWeakObjectPtr<UNiagaraScript>> ScratchPads);
}
