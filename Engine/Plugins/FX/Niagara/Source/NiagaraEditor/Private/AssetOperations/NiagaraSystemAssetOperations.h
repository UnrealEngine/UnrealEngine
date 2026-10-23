// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

class UNiagaraEmitter;
class UNiagaraSystem;

struct FNiagaraVariableBase;
struct FNiagaraVariant;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEmitterRenamed, UNiagaraSystem&, FGuid);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEmitterEnabledChanged, UNiagaraSystem&, FGuid);

	/** Broadcasts after the native rename setter runs, before the operation's transaction scope ends. */
	FOnEmitterRenamed& OnEmitterRenamed();

	/** Broadcasts after an enabled-state change, before the operation's transaction scope ends. */
	FOnEmitterEnabledChanged& OnEmitterEnabledChanged();

	/**
	 * Callers must detach live handle views before adding, then refresh them afterward.
	 * In placeholder systems, bCreateCopy selects duplication instead of direct insertion.
	 */
	FGuid AddEmitter(UNiagaraSystem& System, UNiagaraEmitter& Emitter, FGuid EmitterVersion, bool bCreateCopy = true, bool bShouldTransact = true);

	/** Callers must detach live handle views before removal, then refresh them afterward. */
	void DeleteEmitters(UNiagaraSystem& System, const TSet<FGuid>& EmitterHandleIds, bool bShouldTransact = true);

	/** Missing handles and unchanged values return false without a transaction or notification. */
	bool SetEmitterEnabled(UNiagaraSystem& System, const FGuid& EmitterHandleId, bool bEnabled, bool bRequestRecompile = true, bool bShouldTransact = true);

	/**
	 * Renames an emitter handle and broadcasts OnEmitterRenamed.
	 * Callers own UI name validation.
	 * Returns true when the native setter is invoked, even if name sanitization leaves the name unchanged.
	 * Returns false for a missing handle or a case-sensitive match to the requested name before sanitization.
	 */
	bool RenameEmitter(UNiagaraSystem& System, const FGuid& EmitterHandleId, FName NewName, bool bShouldTransact = true);

	void AddUserParameter(UNiagaraSystem& System, const FNiagaraVariableBase& UserParameter, bool bShouldTransact = true);

	/** Rejects missing parameters, mismatched data-interface classes and incorrect byte sizes before modifying the system. */
	bool SetUserParameterDefaultValue(UNiagaraSystem& System, const FNiagaraVariableBase& UserParameter,
		const FNiagaraVariant& DefaultValue, bool bShouldTransact = true);
}
