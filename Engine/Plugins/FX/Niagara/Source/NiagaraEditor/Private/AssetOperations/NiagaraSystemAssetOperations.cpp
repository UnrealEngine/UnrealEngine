// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraSystemAssetOperations.h"

#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"

namespace UE::Niagara::AssetOperations
{

FOnEmitterRenamed& OnEmitterRenamed()
{
	static FOnEmitterRenamed Delegate;
	return Delegate;
}

bool RenameEmitter(UNiagaraSystem& System, const FGuid& EmitterHandleId, FName NewName)
{
	for (FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		if (EmitterHandle.GetId() == EmitterHandleId)
		{
			if (EmitterHandle.GetName().IsEqual(NewName, ENameCase::CaseSensitive, false))
			{
				return false;
			}
			FScopedTransaction ScopedTransaction(NSLOCTEXT("NiagaraEmitterEditor", "EditEmitterNameTransaction", "Edit emitter name"));
			System.Modify();
			EmitterHandle.SetName(NewName, System);
			OnEmitterRenamed().Broadcast(System, EmitterHandleId);
			return true;
		}
	}
	return false;
}

}
