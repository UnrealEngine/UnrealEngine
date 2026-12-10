// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiSimulationStages.h"

#include "AssetOperations/NiagaraSimulationStageAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiSimulationStages)

namespace NiagaraEditApiSimulationStagesPrivate
{
	using UE::Niagara::EditApi::FormatId;
	using UE::Niagara::EditApi::RaiseError;

	/** A standard emitter's handle, or null with OutError set. */
	const FNiagaraEmitterHandle* FindEmitterHandle(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, FString& OutError)
	{
		if (System == nullptr)
		{
			OutError = TEXT("System is null.");
			return nullptr;
		}
		const FNiagaraEmitterHandle* Handle = UE::Niagara::EditApi::FindEmitterHandle(*System, EmitterHandle, OutError);
		if (Handle == nullptr)
		{
			return nullptr;
		}
		// A lightweight handle still carries an empty standard emitter, so its data alone would not tell.
		if (Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless || Handle->GetEmitterData() == nullptr)
		{
			OutError = FString::Printf(TEXT("Emitter '%s' is lightweight; lightweight emitters have no simulation stages."), *Handle->GetName().ToString());
			return nullptr;
		}
		return Handle;
	}

	FString DescribeStageCount(int32 NumStages)
	{
		return FString::Printf(TEXT("%d %s"), NumStages, NumStages == 1 ? TEXT("stage") : TEXT("stages"));
	}

	/** A stage added from script has no name until one is set, so it is named by its object. */
	FString DescribeStage(const UNiagaraSimulationStageBase& SimulationStage)
	{
		return FString::Printf(TEXT("'%s'"), SimulationStage.SimulationStageName.IsNone() ? *SimulationStage.GetName() : *SimulationStage.SimulationStageName.ToString());
	}

	/** The stage's position in its emitter's execution order, or INDEX_NONE with OutError set once it has been removed. */
	int32 FindStageIndex(const UNiagaraSimulationStageBase& SimulationStage, int32& OutNumStages, FString& OutError)
	{
		const FVersionedNiagaraEmitterData* EmitterData = SimulationStage.GetOuterEmitter().GetEmitterData();
		const int32 Index = EmitterData ? EmitterData->GetSimulationStages().IndexOfByKey(&SimulationStage) : INDEX_NONE;
		OutNumStages = EmitterData ? EmitterData->GetSimulationStages().Num() : 0;
		if (Index == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("Stage %s is no longer one of its emitter's stages."), *DescribeStage(SimulationStage));
		}
		return Index;
	}
}

TArray<UNiagaraSimulationStageBase*> UNiagaraEditApiSimulationStages::GetSimulationStages(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const
{
	using namespace NiagaraEditApiSimulationStagesPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandle, Error);
	if (!Handle)
	{
		RaiseError<void>(Error);
		return TArray<UNiagaraSimulationStageBase*>();
	}
	return TArray<UNiagaraSimulationStageBase*>(Handle->GetEmitterData()->GetSimulationStages());
}

UNiagaraSimulationStageBase* UNiagaraEditApiSimulationStages::AddSimulationStage(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, TSubclassOf<UNiagaraSimulationStageBase> StageClass, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiSimulationStagesPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandle, Error);
	if (!Handle)
	{
		RaiseError<void>(Error);
		return nullptr;
	}
	if (StageClass == nullptr || StageClass->HasAnyClassFlags(CLASS_Abstract))
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' is not a concrete simulation stage class; use NiagaraSimulationStageGeneric."), *GetNameSafe(StageClass.Get())));
		return nullptr;
	}
	// The stack adds them and flags the issue for the user to fix; a script would get stages that silently never run.
	if (Handle->GetEmitterData()->SimTarget != ENiagaraSimTarget::GPUComputeSim)
	{
		RaiseError<void>(FString::Printf(TEXT("Emitter '%s' simulates on the CPU, which does not run simulation stages; switch its Sim Target to GPU Compute Sim first."), *Handle->GetName().ToString()));
		return nullptr;
	}
	const int32 NumStages = Handle->GetEmitterData()->GetSimulationStages().Num();
	if (Index != INDEX_NONE && (Index < 0 || Index > NumStages))
	{
		RaiseError<void>(FString::Printf(TEXT("Index %d is out of range; emitter '%s' has %s, so use 0 to %d, or -1 to append."), Index, *Handle->GetName().ToString(), *DescribeStageCount(NumStages), NumStages));
		return nullptr;
	}
	UNiagaraSimulationStageBase* SimulationStage = UE::Niagara::AssetOperations::AddSimulationStage(Handle->GetInstance(), StageClass, Index, bShouldTransact);
	if (!SimulationStage)
	{
		RaiseError<void>(FString::Printf(TEXT("Could not add a stage to emitter '%s'; it has no script graph."), *Handle->GetName().ToString()));
	}
	return SimulationStage;
}

void UNiagaraEditApiSimulationStages::RemoveSimulationStage(UNiagaraSimulationStageBase* SimulationStage, bool bShouldTransact)
{
	using namespace NiagaraEditApiSimulationStagesPrivate;
	if (!SimulationStage)
	{
		RaiseError<void>(TEXT("Simulation stage is null."));
		return;
	}
	FString Error;
	int32 NumStages = 0;
	if (FindStageIndex(*SimulationStage, NumStages, Error) == INDEX_NONE)
	{
		RaiseError<void>(Error);
		return;
	}
	if (UE::Niagara::AssetOperations::IsSimulationStageInherited(*SimulationStage))
	{
		RaiseError<void>(FString::Printf(TEXT("Stage %s is inherited from the parent emitter and can only be removed there."), *DescribeStage(*SimulationStage)));
		return;
	}
	if (!UE::Niagara::AssetOperations::RemoveSimulationStage(*SimulationStage, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Could not remove stage %s; it has no script, or its emitter has no script graph."), *DescribeStage(*SimulationStage)));
	}
}

void UNiagaraEditApiSimulationStages::MoveSimulationStage(UNiagaraSimulationStageBase* SimulationStage, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiSimulationStagesPrivate;
	if (!SimulationStage)
	{
		RaiseError<void>(TEXT("Simulation stage is null."));
		return;
	}
	FString Error;
	int32 NumStages = 0;
	const int32 CurrentIndex = FindStageIndex(*SimulationStage, NumStages, Error);
	if (CurrentIndex == INDEX_NONE)
	{
		RaiseError<void>(Error);
		return;
	}
	if (Index < 0 || Index >= NumStages)
	{
		RaiseError<void>(FString::Printf(TEXT("Index %d is out of range; the emitter has %s, so use 0 to %d."), Index, *DescribeStageCount(NumStages), NumStages - 1));
		return;
	}
	if (UE::Niagara::AssetOperations::IsSimulationStageInherited(*SimulationStage))
	{
		RaiseError<void>(FString::Printf(TEXT("Stage %s is inherited from the parent emitter and can only be moved there."), *DescribeStage(*SimulationStage)));
		return;
	}
	if (Index == CurrentIndex)
	{
		return;
	}
	// The operation takes the insert position in the current order, which is one past the final index when moving later.
	const int32 InsertIndex = Index > CurrentIndex ? Index + 1 : Index;
	if (!UE::Niagara::AssetOperations::MoveSimulationStage(*SimulationStage, InsertIndex, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Could not move stage %s."), *DescribeStage(*SimulationStage)));
	}
}
