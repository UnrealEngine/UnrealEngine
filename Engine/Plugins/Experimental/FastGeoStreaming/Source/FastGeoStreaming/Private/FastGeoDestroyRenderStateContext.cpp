// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoDestroyRenderStateContext.h"
#include "Decals/DecalBatching.h"
#include "PrimitiveSceneProxy.h"
#include "SceneInterface.h"

FFastGeoDestroyRenderStateContext::FFastGeoDestroyRenderStateContext(FSceneInterface* InScene)
	: Scene(InScene)
{
}

FFastGeoDestroyRenderStateContext::~FFastGeoDestroyRenderStateContext()
{
	if (!PrimitiveSceneProxies.IsEmpty())
	{
		Scene->BatchRemovePrimitives(MoveTemp(PrimitiveSceneProxies));
	}
	for (FDecalPrimitive* DecalPrimitive : DecalPrimitives)
	{
		FDecalPrimitive::RemoveAndDelete(DecalPrimitive);
	}
}

void FFastGeoDestroyRenderStateContext::DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FPrimitiveSceneProxy* InPrimitiveSceneProxy, FSceneInterface* InScene)
{
	check(InScene);
	check(InPrimitiveSceneProxy);

	if (InContext)
	{
		InContext->PrimitiveSceneProxies.Add(InPrimitiveSceneProxy);
	}
	else
	{
		InScene->BatchRemovePrimitives({ InPrimitiveSceneProxy });
	}
}

void FFastGeoDestroyRenderStateContext::DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FDecalPrimitive* InDecalPrimitive, FSceneInterface* InScene)
{
	check(InScene);
	check(InDecalPrimitive);
	check(InDecalPrimitive->GetScene() == InScene);

	if (InContext)
	{
		InContext->DecalPrimitives.Add(InDecalPrimitive);
	}
	else
	{
		FDecalPrimitive::RemoveAndDelete(InDecalPrimitive);
	}
}
