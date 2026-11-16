// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassDestroyRenderStateContext.h"

#include "SceneProxies/DeferredDecalProxy.h"
#include "PrimitiveSceneProxy.h"
#include "SceneInterface.h"

FMassDestroyRenderStateContext::FMassDestroyRenderStateContext(const TNotNull<FSceneInterface*> InScene)
	: Scene(InScene)
{
}

FMassDestroyRenderStateContext::~FMassDestroyRenderStateContext()
{
	Process();
}

template <>
TArray<FPrimitiveSceneProxy*>& FMassDestroyRenderStateContext::GetBatch<FPrimitiveSceneProxy>()
{
	return PrimitiveSceneProxies;
}

template <>
TArray<FDeferredDecalProxy*>& FMassDestroyRenderStateContext::GetBatch<FDeferredDecalProxy>()
{
	return DeferredDecalProxies;
}

void FMassDestroyRenderStateContext::RemoveBatch(const TNotNull<FSceneInterface*> InScene, TArray<FPrimitiveSceneProxy*>&& InProxies)
{
	InScene->BatchRemovePrimitives(MoveTemp(InProxies));
}

void FMassDestroyRenderStateContext::RemoveBatch(const TNotNull<FSceneInterface*> InScene, TArray<FDeferredDecalProxy*>&& InProxies)
{
	TArray<FDeferredDecalUpdateParams> BatchParams;
	BatchParams.Reserve(InProxies.Num());
	for (FDeferredDecalProxy* Proxy : InProxies)
	{
		BatchParams.Add(
			{
				.DecalProxy = Proxy,
				.OperationType = FDeferredDecalUpdateParams::EOperationType::RemoveFromSceneAndDelete
			});
	}
	InScene->BatchUpdateDecals(MoveTemp(BatchParams));
}

template <typename TProxy>
void FMassDestroyRenderStateContext::DestroyProxyInternal(FMassDestroyRenderStateContext* InContext, TProxy* InProxy, FSceneInterface* InScene)
{
	check(InScene);
	check(InProxy);

	if (InContext)
	{
		checkf(InScene == InContext->Scene, TEXT("Expecting the scene to match the context one"));
		InContext->GetBatch<TProxy>().Add(InProxy);
	}
	else
	{
		RemoveBatch(InScene, TArray<TProxy*>{ InProxy });
	}
}

template <typename TProxy>
void FMassDestroyRenderStateContext::ProcessBatch()
{
	TArray<TProxy*>& Batch = GetBatch<TProxy>();
	if (!Batch.IsEmpty())
	{
		RemoveBatch(Scene, MoveTemp(Batch));
		Batch.Reset();
	}
}

void FMassDestroyRenderStateContext::Process()
{
	ProcessBatch<FPrimitiveSceneProxy>();
	ProcessBatch<FDeferredDecalProxy>();
}

void FMassDestroyRenderStateContext::DestroyProxy(FMassDestroyRenderStateContext* InContext, FPrimitiveSceneProxy* InPrimitiveSceneProxy, FSceneInterface* InScene)
{
	DestroyProxyInternal(InContext, InPrimitiveSceneProxy, InScene);
}

void FMassDestroyRenderStateContext::DestroyProxy(FMassDestroyRenderStateContext* InContext, FDeferredDecalProxy* InDeferredDecalProxy, FSceneInterface* InScene)
{
	DestroyProxyInternal(InContext, InDeferredDecalProxy, InScene);
}
