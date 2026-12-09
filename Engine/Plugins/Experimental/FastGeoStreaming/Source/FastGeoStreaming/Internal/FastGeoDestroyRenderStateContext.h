// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"

class FSceneInterface;
class FDecalPrimitive;
class FPrimitiveSceneProxy;
struct FPrimitiveProxyRelease;
struct FPrimitiveSceneInfoData;

class FFastGeoDestroyRenderStateContext
{
public:
	FFastGeoDestroyRenderStateContext(FSceneInterface* InScene);
	~FFastGeoDestroyRenderStateContext();

	/** Takes the primitive's proxy and entity out of its scene data and removes them, with the context's batch when there is one: the scene
	 *  releases the entity as it destroys the proxy's resources (UE::StateStream::Primitive::ReleaseSceneProxy), from an async job too. */
	static void DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FPrimitiveSceneInfoData& InSceneData, FSceneInterface* InScene);
	static void DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FDecalPrimitive* InDecalPrimitive, FSceneInterface* InScene);

private:
	FSceneInterface* Scene;
	/** The primitive proxies to remove, each with its entity */
	TArray<FPrimitiveProxyRelease> PrimitiveProxyReleases;
	TArray<FDecalPrimitive*> DecalPrimitives;
};
