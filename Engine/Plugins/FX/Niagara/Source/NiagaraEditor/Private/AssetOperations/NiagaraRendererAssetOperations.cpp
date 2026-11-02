// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraRendererAssetOperations.h"

#include "NiagaraEmitter.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScriptMergeManager.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"

#define LOCTEXT_NAMESPACE "NiagaraRendererAssetOperations"

namespace UE::Niagara::AssetOperations
{

bool HasBaseRenderer(FVersionedNiagaraEmitter Emitter, const UNiagaraRendererProperties* Renderer)
{
	const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	if (EmitterData == nullptr || Renderer == nullptr)
	{
		return false;
	}

	const FVersionedNiagaraEmitter Parent = EmitterData->GetParent();
	return Parent.Emitter != nullptr && FNiagaraScriptMergeManager::Get()->HasBaseRenderer(Parent, Renderer->GetMergeId());
}

bool CanMoveRenderer(FVersionedNiagaraEmitter Emitter, const UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bAllowInherited)
{
	const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	if (EmitterData == nullptr || Renderer == nullptr)
	{
		return false;
	}

	const auto& Renderers = EmitterData->GetRenderers();
	const int32 CurrentIndex = Renderers.IndexOfByKey(Renderer);
	return CurrentIndex != INDEX_NONE && CurrentIndex != NewIndex && Renderers.IsValidIndex(NewIndex) && (bAllowInherited || !HasBaseRenderer(Emitter, Renderer));
}

bool CanMoveRenderer(const UNiagaraStatelessEmitter* Emitter, const UNiagaraRendererProperties* Renderer, int32 NewIndex)
{
	if (Emitter == nullptr || Renderer == nullptr)
	{
		return false;
	}

	const auto& Renderers = Emitter->GetRenderers();
	const int32 CurrentIndex = Renderers.IndexOfByKey(Renderer);
	return CurrentIndex != INDEX_NONE && CurrentIndex != NewIndex && Renderers.IsValidIndex(NewIndex);
}

bool MoveRenderer(FVersionedNiagaraEmitter Emitter, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact, bool bAllowInherited)
{
	if (!CanMoveRenderer(Emitter, Renderer, NewIndex, bAllowInherited))
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveRenderer", "Move renderer"), bShouldTransact);
	Emitter.Emitter->MoveRenderer(Renderer, NewIndex, Emitter.Version);
	return true;
}

bool MoveRenderer(UNiagaraStatelessEmitter* Emitter, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact)
{
	if (!CanMoveRenderer(Emitter, Renderer, NewIndex))
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveRenderer", "Move renderer"), bShouldTransact);
	Emitter->MoveRenderer(Renderer, NewIndex, FGuid());
	return true;
}

}

#undef LOCTEXT_NAMESPACE
