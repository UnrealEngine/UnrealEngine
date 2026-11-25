// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraEmitter.h"
#include "StructUtils/StructView.h"

class UNiagaraScript;

namespace UE::Niagara::AssetOperations
{

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnEventHandlerListChanged, const FVersionedNiagaraEmitter&);

	/** Broadcasts within the transaction after the handler list and its graph are consistent. */
	FOnEventHandlerListChanged& OnEventHandlerListChanged();

	/** Creates the script and output graph. Only authored settings are copied from Properties. */
	UNiagaraScript* AddEventHandler(const FVersionedNiagaraEmitter& Emitter, const FNiagaraEventScriptProperties& Properties = FNiagaraEventScriptProperties(), bool bShouldTransact = true);

	/** Removes the handler and its graph traversal; inherited and detached scripts are refused. */
	bool RemoveEventHandler(UNiagaraScript& Script, bool bShouldTransact = true);

	/** Borrowed until the emitter's handlers change; empty for a script outside its owner's handler list. */
	TConstStructView<FNiagaraEventScriptProperties> GetEventHandlerProperties(const UNiagaraScript& Script);

	/** Writes authored settings, preserving the script and generated dataset information. */
	bool SetEventHandlerProperties(UNiagaraScript& Script, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact = true);

	bool IsEventHandlerInherited(const UNiagaraScript& Script);

	/** Restores the parent handler's settings without replacing the child's script or modules. */
	bool ResetEventHandlerToBase(UNiagaraScript& Script, bool bShouldTransact = true);

}
