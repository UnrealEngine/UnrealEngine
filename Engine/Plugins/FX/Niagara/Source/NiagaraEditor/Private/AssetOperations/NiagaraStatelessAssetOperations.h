// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"

class UNiagaraStatelessEmitter;
class UNiagaraStatelessModule;

struct FNiagaraEmitterStateData;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnStatelessEmitterChanged, UNiagaraStatelessEmitter&);

	/**
	 * Broadcasts after a stateless emitter's data changes, before the operation's transaction scope ends.
	 *
	 * The spawn rows hold non-owning views into SpawnInfos, so resizing that array leaves them addressing a freed
	 * allocation. A listener has to rebuild them rather than only redraw, and every registered view model needs telling
	 * rather than whichever one happens to be first.
	 */
	FOnStatelessEmitterChanged& OnStatelessEmitterChanged();

	/**
	 * Broadcasts and requests a recompile. Each operation posts its own property change first, naming the member it
	 * edited. A caller making several edits to one emitter suppresses this per edit and calls it once at the end; the
	 * compile runs with no editor open, so batching is worth as much headless as it is in the editor.
	 */
	void FinishStatelessEmitterChange(UNiagaraStatelessEmitter& Emitter);

	/**
	 * Finishes a change to the spawn entries: rebuilds the rows, then posts, then recompiles.
	 *
	 * The order matters. Posting is what makes the details panel read the rows, and a resize has already left their
	 * views on a freed allocation, so suppressing this per edit has to suppress the post with it.
	 */
	void FinishSpawnInfosChange(UNiagaraStatelessEmitter& Emitter);

	/** Adds a spawn entry with its type set, and returns the SourceId the engine assigned it. */
	FGuid AddSpawnInfo(UNiagaraStatelessEmitter& Emitter, ENiagaraStatelessSpawnInfoType Type, bool bShouldTransact = true, bool bFinishChange = true);

	/**
	 * Writes NewValue over Target, which the caller resolved and which must belong to Emitter.
	 * An entry saved before SourceIds existed is given one first, so it can be addressed afterwards.
	 */
	void SetSpawnInfo(UNiagaraStatelessEmitter& Emitter, FNiagaraStatelessSpawnInfo& Target, const FNiagaraStatelessSpawnInfo& NewValue, bool bShouldTransact = true, bool bFinishChange = true);

	/** Removes the entry with this SourceId. Returns false when no entry has it, without modifying the emitter. */
	bool RemoveSpawnInfo(UNiagaraStatelessEmitter& Emitter, const FGuid& SourceId, bool bShouldTransact = true, bool bFinishChange = true);

	/** Replaces the emitter state, which carries the loop behaviour and its duration and delay distributions. */
	void SetEmitterState(UNiagaraStatelessEmitter& Emitter, const FNiagaraEmitterStateData& State, bool bShouldTransact = true, bool bFinishChange = true);

	/** Callers check CanDisableModule first; a mandatory module silently ignoring the write would be worse. */
	void SetModuleEnabled(UNiagaraStatelessModule& Module, bool bEnabled, bool bShouldTransact = true, bool bFinishChange = true);
}
