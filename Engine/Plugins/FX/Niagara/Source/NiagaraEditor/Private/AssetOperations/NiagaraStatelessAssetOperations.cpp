// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraStatelessAssetOperations.h"

#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"

#define LOCTEXT_NAMESPACE "NiagaraStatelessAssetOperations"

namespace UE::Niagara::AssetOperations
{
namespace Private
{
	void RequestCompileFor(UNiagaraStatelessEmitter& Emitter)
	{
		if (UNiagaraSystem* System = Emitter.GetTypedOuter<UNiagaraSystem>())
		{
			System->RequestCompile(false);
		}
	}
} // namespace Private

FOnStatelessEmitterChanged& OnStatelessEmitterChanged()
{
	static FOnStatelessEmitterChanged Delegate;
	return Delegate;
}

void FinishStatelessEmitterChange(UNiagaraStatelessEmitter& Emitter)
{
	OnStatelessEmitterChanged().Broadcast(Emitter);
	Private::RequestCompileFor(Emitter);
}

void FinishSpawnInfosChange(UNiagaraStatelessEmitter& Emitter)
{
	OnStatelessEmitterChanged().Broadcast(Emitter);

	// Dispatched through UObject so the call cannot bind directly to the emitter's unexported override.
	FPropertyChangedEvent ChangeEvent(FindFProperty<FProperty>(UNiagaraStatelessEmitter::StaticClass(), TEXT("SpawnInfos")), EPropertyChangeType::ValueSet);
	static_cast<UObject&>(Emitter).PostEditChangeProperty(ChangeEvent);

	Private::RequestCompileFor(Emitter);
}

FGuid AddSpawnInfo(UNiagaraStatelessEmitter& Emitter, ENiagaraStatelessSpawnInfoType Type, bool bShouldTransact, bool bFinishChange)
{
	const FScopedTransaction Transaction(LOCTEXT("AddSpawnInfo", "Add lightweight spawn info"), bShouldTransact);
	Emitter.Modify();
	FNiagaraStatelessSpawnInfo& SpawnInfo = Emitter.AddSpawnInfo();
	SpawnInfo.Type = Type;
	const FGuid NewSourceId = SpawnInfo.SourceId;
	if (bFinishChange)
	{
		FinishSpawnInfosChange(Emitter);
	}
	return NewSourceId;
}

void SetSpawnInfo(UNiagaraStatelessEmitter& Emitter, FNiagaraStatelessSpawnInfo& Target, const FNiagaraStatelessSpawnInfo& NewValue, bool bShouldTransact, bool bFinishChange)
{
	const FScopedTransaction Transaction(LOCTEXT("SetSpawnInfo", "Set lightweight spawn info"), bShouldTransact);
	Emitter.Modify();
	// An entry saved before SourceIds existed keeps the one assigned here, so it can be addressed afterwards.
	const FGuid SourceId = Target.SourceId.IsValid() ? Target.SourceId : FGuid::NewGuid();
	Target = NewValue;
	Target.SourceId = SourceId;
	if (bFinishChange)
	{
		FinishSpawnInfosChange(Emitter);
	}
}

bool RemoveSpawnInfo(UNiagaraStatelessEmitter& Emitter, const FGuid& SourceId, bool bShouldTransact, bool bFinishChange)
{
	if (Emitter.FindSpawnInfoBySourceId(SourceId) == nullptr)
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveSpawnInfo", "Remove lightweight spawn info"), bShouldTransact);
	Emitter.Modify();
	FGuid SourceIdToRemove = SourceId;
	Emitter.RemoveSpawnInfoBySourceId(SourceIdToRemove);
	if (bFinishChange)
	{
		FinishSpawnInfosChange(Emitter);
	}
	return true;
}

void SetEmitterState(UNiagaraStatelessEmitter& Emitter, const FNiagaraEmitterStateData& State, bool bShouldTransact, bool bFinishChange)
{
	const FScopedTransaction Transaction(LOCTEXT("SetEmitterState", "Set lightweight emitter state"), bShouldTransact);
	Emitter.Modify();
	Emitter.SetEmitterState(State);
	if (bFinishChange)
	{
		FinishStatelessEmitterChange(Emitter);
	}
}

void SetModuleEnabled(UNiagaraStatelessModule& Module, bool bEnabled, bool bShouldTransact, bool bFinishChange)
{
	const FScopedTransaction Transaction(LOCTEXT("SetModuleEnabled", "Set lightweight module enabled"), bShouldTransact);
	Module.Modify();
	Module.SetIsModuleEnabled(bEnabled);
	FPropertyChangedEvent ChangeEvent(FindFProperty<FProperty>(UNiagaraStatelessModule::StaticClass(), UNiagaraStatelessModule::PrivateMemberNames::bModuleEnabled), EPropertyChangeType::ValueSet);
	Module.PostEditChangeProperty(ChangeEvent);
	if (bFinishChange)
	{
		if (UNiagaraStatelessEmitter* Emitter = Module.GetTypedOuter<UNiagaraStatelessEmitter>())
		{
			FinishStatelessEmitterChange(*Emitter);
		}
	}
}

} // namespace UE::Niagara::AssetOperations

#undef LOCTEXT_NAMESPACE
