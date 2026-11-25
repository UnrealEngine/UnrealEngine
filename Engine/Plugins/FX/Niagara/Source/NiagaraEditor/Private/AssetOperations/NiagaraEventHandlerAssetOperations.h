// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraEventHandlerHandle.h"
#include "NiagaraEmitter.h"

struct FNiagaraEmitterHandle;

namespace UE::Niagara::AssetOperations
{

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnEventHandlerListChanged, const FVersionedNiagaraEmitter&);

	/** Broadcasts within the transaction after the handler list and its graph are consistent. */
	FOnEventHandlerListChanged& OnEventHandlerListChanged();

	/** Creates the script and output graph. Only authored settings are copied from Properties. */
	FNiagaraEventHandlerHandle CreateEventHandler(const FNiagaraEmitterHandle& EmitterHandle, const FNiagaraEventScriptProperties& Properties = FNiagaraEventScriptProperties(), bool bShouldTransact = true);

	/** Removes the handler and its graph traversal; inherited and detached scripts are refused. */
	bool RemoveEventHandler(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact = true);

	/** Writes authored settings, preserving the script and generated dataset information. */
	bool SetEventHandlerProperties(const FNiagaraEventHandlerHandle& EventHandler, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact = true);

	bool IsEventHandlerInherited(const FNiagaraEventHandlerHandle& EventHandler);

	/** Restores the parent handler's settings without replacing the child's script or modules. */
	bool ResetEventHandlerToBase(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact = true);

}
