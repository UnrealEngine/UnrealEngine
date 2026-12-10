// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassDestroyRenderStateContext.h"

#include "Decals/DecalBatching.h"
#include "PrimitiveSceneProxy.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamPrimitiveUtils.h"

FMassDestroyRenderStateContext::FMassDestroyRenderStateContext(const TNotNull<FSceneInterface*> InScene)
	: Scene(InScene)
{
}

FMassDestroyRenderStateContext::~FMassDestroyRenderStateContext()
{
	Process();
}

template <>
TArray<FPrimitiveProxyRelease>& FMassDestroyRenderStateContext::GetBatch<FPrimitiveProxyRelease>()
{
	return PrimitiveProxyReleases;
}

template <>
TArray<FDecalPrimitive*>& FMassDestroyRenderStateContext::GetBatch<FDecalPrimitive*>()
{
	return DecalPrimitives;
}

void FMassDestroyRenderStateContext::RemoveBatch(const TNotNull<FSceneInterface*> InScene, TArray<FPrimitiveProxyRelease>&& InEntries)
{
	// The scene the proxies were added to releases the entities and destroys the proxies' resources in one write scope.
	UE::StateStream::Primitive::ReleaseSceneProxy(InEntries);
}

void FMassDestroyRenderStateContext::RemoveBatch(const TNotNull<FSceneInterface*> InScene, TArray<FDecalPrimitive*>&& InEntries)
{
	for (FDecalPrimitive* Primitive : InEntries)
	{
		FDecalPrimitive::RemoveAndDelete(Primitive);
	}
}

template <typename TEntry>
void FMassDestroyRenderStateContext::DestroyProxyInternal(FMassDestroyRenderStateContext* InContext, TEntry&& InEntry, FSceneInterface* InScene)
{
	check(InScene);

	if (InContext)
	{
		checkf(InScene == InContext->Scene, TEXT("Expecting the scene to match the context one"));
		InContext->GetBatch<TEntry>().Add(MoveTemp(InEntry));
	}
	else
	{
		// Built by Add: an initializer list copies, and a primitive's entry holds a move-only entity handle.
		TArray<TEntry> Batch;
		Batch.Add(MoveTemp(InEntry));
		RemoveBatch(InScene, MoveTemp(Batch));
	}
}

template <typename TEntry>
void FMassDestroyRenderStateContext::ProcessBatch()
{
	TArray<TEntry>& Batch = GetBatch<TEntry>();
	if (!Batch.IsEmpty())
	{
		RemoveBatch(Scene, MoveTemp(Batch));
		Batch.Reset();
	}
}

void FMassDestroyRenderStateContext::Process()
{
	ProcessBatch<FPrimitiveProxyRelease>();
	ProcessBatch<FDecalPrimitive*>();
}

void FMassDestroyRenderStateContext::DestroyProxy(FMassDestroyRenderStateContext* InContext, FPrimitiveSceneInfoData& InSceneData, FSceneInterface* InScene)
{
	check(InSceneData.SceneProxy);
	DestroyProxyInternal(InContext, UE::StateStream::Primitive::MakeProxyRelease(InSceneData), InScene);
}

void FMassDestroyRenderStateContext::DestroyProxy(FMassDestroyRenderStateContext* InContext, FDecalPrimitive* InDecalPrimitive, FSceneInterface* InScene)
{
	check(InDecalPrimitive);
	DestroyProxyInternal(InContext, MoveTemp(InDecalPrimitive), InScene);
}
