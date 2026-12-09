// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FastGeoDestroyRenderStateContext.h"
#include "Decals/DecalBatching.h"
#include "PrimitiveSceneProxy.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamPrimitiveUtils.h"

FFastGeoDestroyRenderStateContext::FFastGeoDestroyRenderStateContext(FSceneInterface* InScene)
	: Scene(InScene)
{
}

FFastGeoDestroyRenderStateContext::~FFastGeoDestroyRenderStateContext()
{
	if (!PrimitiveProxyReleases.IsEmpty())
	{
		// The scene's remove command destroys the resources and takes the primitives out at the next scene update, whichever tick the
		// releases land in: no scene update sees a primitive whose resources are gone.
		UE::StateStream::Primitive::ReleaseSceneProxy(PrimitiveProxyReleases);
	}
	for (FDecalPrimitive* DecalPrimitive : DecalPrimitives)
	{
		FDecalPrimitive::RemoveAndDelete(DecalPrimitive);
	}
}

void FFastGeoDestroyRenderStateContext::DestroyProxy(FFastGeoDestroyRenderStateContext* InContext, FPrimitiveSceneInfoData& InSceneData, FSceneInterface* InScene)
{
	check(InScene);
	check(InSceneData.SceneProxy);

	if (InContext)
	{
		InContext->PrimitiveProxyReleases.Add(UE::StateStream::Primitive::MakeProxyRelease(InSceneData));
	}
	else
	{
		UE::StateStream::Primitive::ReleaseSceneProxy(&InSceneData);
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
