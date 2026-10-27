// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"

class UObject;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraSystem;
struct FVersionedNiagaraEmitter;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnModuleEnabledChanged, UNiagaraNodeFunctionCall&);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnModuleRemoved, UNiagaraSystem&, UNiagaraNodeFunctionCall&, const TArray<UObject*>&);

	/** Broadcasts after applying the enabled state, including repeated values, within the operation's transaction scope. */
	FOnModuleEnabledChanged& OnModuleEnabledChanged();

	/** Broadcasts after removal and layout, within the transaction scope. The payload contains removed parameter DIs. */
	FOnModuleRemoved& OnModuleRemoved();

	/** BaseEmitter is selected by the caller; an empty context treats modules as non-inherited. */
	bool CanMoveAndDeleteModule(const UNiagaraNodeFunctionCall& ModuleNode, const UNiagaraNodeOutput& OutputNode,
		FVersionedNiagaraEmitter BaseEmitter);

	void SetModuleEnabled(UNiagaraNodeFunctionCall& ModuleNode, bool bEnabled, bool bShouldTransact = true);

	/** Requires a valid stack in OwningSystem. Successful removal publishes OnModuleRemoved. */
	bool RemoveModule(UNiagaraSystem& OwningSystem, FGuid OwningEmitterId, UNiagaraNodeFunctionCall& ModuleNode,
		bool bShouldTransact = true);
}
