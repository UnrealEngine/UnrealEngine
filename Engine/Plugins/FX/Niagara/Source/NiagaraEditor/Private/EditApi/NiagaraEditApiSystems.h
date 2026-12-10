// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "NiagaraEmitterHandle.h"
#include "UObject/Object.h"

#include "NiagaraEditApiSystems.generated.h"

class UNiagaraEmitter;
class UNiagaraScript;
class UNiagaraSystem;

/** Inspects authored system contents and changes emitter membership. Changes to emitter membership, names and enabled state request system compilation, including when the system editor is closed. */
UCLASS()
class UNiagaraEditApiSystems : public UObject
{
	GENERATED_BODY()

public:
	/** Returns ordered handle snapshots, not live system membership. Re-query after structural edits; referenced UObjects are not deep copies. A null System raises a script error. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraEmitterHandle> GetEmitterHandles(UNiagaraSystem* System) const;

	/** Returns the system-owned spawn script, or None if absent. This is the existing UObject, not a copy. A null System raises a script error. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraScript* GetSystemSpawnScript(UNiagaraSystem* System) const;

	/** Returns the system-owned update script, or None if absent. This is the existing UObject, not a copy. A null System raises a script error. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraScript* GetSystemUpdateScript(UNiagaraSystem* System) const;

	/**
	 * Looks up an emitter by its handle GUID within System. A duplicate system can contain the same GUID. An empty ID or an ID absent from System raises a script error.
	 * @param EmitterId The emitter handle's GUID within System.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEmitterHandle GetEmitterHandle(UNiagaraSystem* System, FGuid EmitterId) const;

	/** Adds an instance of Source. Omitting EmitterVersion selects the asset's exposed version. */
	UFUNCTION(meta = (PythonCallable, CPP_Default_EmitterVersion = "00000000000000000000000000000000"))
	FNiagaraEmitterHandle AddEmitter(UNiagaraSystem* System, UNiagaraEmitter* Source, FGuid EmitterVersion, bool bShouldTransact = true);

	/** Adds the editor's empty standard emitter with initialized scripts, no parent and no default modules or renderers. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEmitterHandle AddEmptyEmitter(UNiagaraSystem* System, bool bShouldTransact = true);

	/**
	 * Renames the instance and updates its references. Invalid or occupied names raise before the system is edited.
	 * @param EmitterHandle Identifies the emitter within System; a handle read before an earlier rename or enable still identifies it.
	 */
	UFUNCTION(meta = (PythonCallable))
	void RenameEmitter(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, const FString& Name, bool bShouldTransact = true);

	/**
	 * Changes the authored enabled flag. Repeating the current value leaves the system unchanged.
	 * @param EmitterHandle Identifies the emitter within System; a handle read before an earlier rename or enable still identifies it.
	 */
	UFUNCTION(meta = (PythonCallable))
	void SetEmitterEnabled(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, bool bEnabled, bool bShouldTransact = true);

	/**
	 * Removes the instance from this system. Its source emitter asset remains available.
	 * @param EmitterHandle Identifies the emitter within System; a handle read before an earlier rename or enable still identifies it.
	 */
	UFUNCTION(meta = (PythonCallable))
	void RemoveEmitter(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, bool bShouldTransact = true);
};
