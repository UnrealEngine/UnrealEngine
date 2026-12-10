// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraEmitterHandle.h"
#include "NiagaraSimulationStageBase.h"
#include "Templates/SubclassOf.h"
#include "UObject/Object.h"

#include "NiagaraEditApiSimulationStages.generated.h"

class UNiagaraSystem;

/**
 * Simulation stages of standard emitters: the edits a plain property write cannot make, since stages live in the emitter's versioned data.
 *
 * A stage's settings are properties, set with set_editor_property; its bindings, such as a data interface iteration source, go
 * through parameter_bindings. An emitter is addressed by its handle, one of system.get_editor_property("emitter_handles").
 *
 * A failure raises and leaves the asset unchanged. A write is one undo step, titled as the stack titles the same edit.
 */
UCLASS()
class UNiagaraEditApiSimulationStages : public UObject
{
	GENERATED_BODY()

public:
	/** In execution order. */
	UFUNCTION(meta = (PythonCallable))
	TArray<UNiagaraSimulationStageBase*> GetSimulationStages(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const;

	/** Adds a stage of StageClass at Index in the execution order, -1 appending. Refused for lightweight and CPU emitters, which run no stages. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraSimulationStageBase* AddSimulationStage(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, TSubclassOf<UNiagaraSimulationStageBase> StageClass, int32 Index = -1, bool bShouldTransact = true);

	/** Inherited stages can only be removed in the parent emitter. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveSimulationStage(UNiagaraSimulationStageBase* SimulationStage, bool bShouldTransact = true);

	/** Moves the stage so it ends up at Index in the execution order. Inherited stages can only be moved in the parent emitter. */
	UFUNCTION(meta = (PythonCallable))
	void MoveSimulationStage(UNiagaraSimulationStageBase* SimulationStage, int32 Index, bool bShouldTransact = true);
};
