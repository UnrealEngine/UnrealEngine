// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraRendererAssetOperations.h"

#include "Containers/Array.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScriptMergeManager.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"

#define LOCTEXT_NAMESPACE "NiagaraRendererAssetOperations"

namespace UE::Niagara::AssetOperations
{

namespace NiagaraRendererAssetOperationsLocal
{
	static bool IsValidRendererMove(const TArray<UNiagaraRendererProperties*>& Renderers, const UNiagaraRendererProperties* Renderer, int32 NewIndex)
	{
		if (Renderer == nullptr)
		{
			return false;
		}
		const int32 CurrentIndex = Renderers.IndexOfByKey(Renderer);
		return CurrentIndex != INDEX_NONE && CurrentIndex != NewIndex && Renderers.IsValidIndex(NewIndex);
	}
}

bool HasBaseRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer)
{
	if (EmitterHandle.GetEmitterMode() != ENiagaraEmitterMode::Standard)
	{
		return false;
	}

	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	if (EmitterData == nullptr || Renderer == nullptr)
	{
		return false;
	}

	const FVersionedNiagaraEmitter Parent = EmitterData->GetParent();
	return Parent.Emitter != nullptr && FNiagaraScriptMergeManager::Get()->HasBaseRenderer(Parent, Renderer->GetMergeId());
}

bool CanMoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer, int32 NewIndex)
{
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		UNiagaraStatelessEmitter* Emitter = EmitterHandle.GetStatelessEmitter();
		return Emitter != nullptr && NiagaraRendererAssetOperationsLocal::IsValidRendererMove(Emitter->GetRenderers(), Renderer, NewIndex);
	}

	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	return EmitterData != nullptr && NiagaraRendererAssetOperationsLocal::IsValidRendererMove(EmitterData->GetRenderers(), Renderer, NewIndex);
}

bool MoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact)
{
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		UNiagaraStatelessEmitter* Emitter = EmitterHandle.GetStatelessEmitter();
		if (!CanMoveRenderer(EmitterHandle, Renderer, NewIndex))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("MoveRenderer", "Move renderer"), bShouldTransact);
		Emitter->MoveRenderer(Renderer, NewIndex, FGuid());
		return true;
	}

	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	if (!CanMoveRenderer(EmitterHandle, Renderer, NewIndex))
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveRenderer", "Move renderer"), bShouldTransact);
	Emitter.Emitter->MoveRenderer(Renderer, NewIndex, Emitter.Version);
	return true;
}

}

#undef LOCTEXT_NAMESPACE
