// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "NiagaraEmitter.h"

class FText;

/** The parent an emitter inherits from, as the emitter's Parent menu sets and removes it. */
namespace UE::Niagara::AssetOperations
{
	/**
	 * Whether SetEmitterParent would have Emitter inherit from NewParent: Emitter must have the version, and NewParent must be a version of an emitter asset other than Emitter that does
	 * not itself inherit from Emitter. When Emitter is an editor's copy of an asset, which saving writes over the asset, pass that asset as EditedAsset so it cannot become its own ancestor.
	 */
	bool CanSetEmitterParent(const FVersionedNiagaraEmitter& Emitter, const FVersionedNiagaraEmitter& NewParent, FText& OutReason, const UNiagaraEmitter* EditedAsset = nullptr);

	/**
	 * Has Emitter inherit from NewParent and merges the parent's changes into it, as Niagara does after a parent changes: what Emitter matches in the parent, by module id and usage id,
	 * becomes inherited and the rest stays its own. Returns whether the merge succeeded, with its results in OutMergeResults. False, with nothing changed, when CanSetEmitterParent refuses
	 * it; false, with the parent set, when the merge fails. OutReason says why in both cases. EditedAsset is as for CanSetEmitterParent.
	 */
	bool SetEmitterParent(const FVersionedNiagaraEmitter& Emitter, const FVersionedNiagaraEmitter& NewParent, const UNiagaraEmitter* EditedAsset = nullptr, FText* OutReason = nullptr, TArray<INiagaraMergeManager::FMergeEmitterResults>* OutMergeResults = nullptr, bool bShouldTransact = true);

	/** Stops Emitter inheriting, keeping what it inherited as its own. False, with nothing changed and OutReason saying why, for a version that does not exist or has no parent. */
	bool RemoveEmitterParent(const FVersionedNiagaraEmitter& Emitter, FText* OutReason = nullptr, bool bShouldTransact = true);
}
