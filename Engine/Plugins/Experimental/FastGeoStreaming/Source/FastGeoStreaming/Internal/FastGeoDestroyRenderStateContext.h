// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

class FSceneInterface;
class FDecalPrimitive;
class FPrimitiveSceneProxy;

class FFastGeoDestroyRenderStateContext
{
public:
	FFastGeoDestroyRenderStateContext(FSceneInterface* InScene);
	~FFastGeoDestroyRenderStateContext();

	static void DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FPrimitiveSceneProxy* InPrimitiveSceneProxy, FSceneInterface* InScene);
	static void DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FDecalPrimitive* InDecalPrimitive, FSceneInterface* InScene);

private:
	FSceneInterface* Scene;
	TArray<FPrimitiveSceneProxy*> PrimitiveSceneProxies;
	TArray<FDecalPrimitive*> DecalPrimitives;
};
