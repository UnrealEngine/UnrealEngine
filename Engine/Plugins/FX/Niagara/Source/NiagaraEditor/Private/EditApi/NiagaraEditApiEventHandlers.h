// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraEventHandlerHandle.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "UObject/Object.h"

#include "NiagaraEditApiEventHandlers.generated.h"

/**
 * Event handler authoring through shared asset operations, owned by the Niagara Edit API subsystem.
 * Obtain an emitter handle from system.emitter_handles[i], then discover or create event handler handles.
 * Properties are value copies: edit them, then commit with SetEventHandlerProperties.
 */
UCLASS()
class UNiagaraEditApiEventHandlers : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraEventHandlerHandle> GetEventHandlers(const FNiagaraEmitterHandle& EmitterHandle) const;

	/** Creates a fresh script and graph; only authored settings are taken from Properties. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEventHandlerHandle CreateEventHandler(const FNiagaraEmitterHandle& EmitterHandle, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact = true);

	/** Inherited handlers can only be removed from their parent emitter. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveEventHandler(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact = true);

	UFUNCTION(meta = (PythonCallable))
	FNiagaraEventScriptProperties GetEventHandlerProperties(const FNiagaraEventHandlerHandle& EventHandler) const;

	UFUNCTION(meta = (PythonCallable))
	void SetEventHandlerProperties(const FNiagaraEventHandlerHandle& EventHandler, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact = true);

	UFUNCTION(meta = (PythonCallable))
	bool IsEventHandlerInherited(const FNiagaraEventHandlerHandle& EventHandler) const;

	/** Resets inherited settings while preserving the child's script and modules. */
	UFUNCTION(meta = (PythonCallable))
	void ResetEventHandlerToBase(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact = true);
};
