// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HairStrandsSceneExtension.h"
#include "RenderGraphBuilder.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"

IMPLEMENT_SCENE_EXTENSION(FHairStrandsSceneExtension);

ISceneExtensionRenderer* FHairStrandsSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	if (!InSceneRenderer.GetDeferredShadingSceneRenderer())
	{
		return nullptr;
	}

	return new FHairStrandsSceneRenderer(InSceneRenderer);
}

FHairStrandsSceneRenderer::FHairStrandsSceneRenderer(FSceneRendererBase& InSceneRenderer)
	: ISceneExtensionRenderer(InSceneRenderer)
{
}

void FHairStrandsSceneRenderer::PostRender(FRDGBuilder& GraphBuilder)
{
	// Dellocate transient resourcse
	FHairTransientResources* TransientResources = Scene.GetExtension<FHairStrandsSceneExtension>().GetTransientResources();
	if (TransientResources)
	{
		*TransientResources = FHairTransientResources();
	}
}

FHairTransientResources* FHairStrandsSceneExtension::AllocateTransientResources(FRDGBuilder& GraphBuilder, const FVector& PreViewTranslation)
{
	if (HairStrandsSceneData.TransientResources == nullptr)
	{
		HairStrandsSceneData.TransientResources = MakeUnique<FHairTransientResources>();
	}

	const uint32 InstanceCount = HairStrandsSceneData.RegisteredProxies.Num();
	FHairTransientResources* Out = HairStrandsSceneData.TransientResources.Get();
	*Out = FHairTransientResources();
	Out->TranslatedWorldOffsetView0 = PreViewTranslation;
	if (InstanceCount > 0)
	{
		Out->bIsGroupAABBValid.Init(false, InstanceCount);

		// Change this into a structure buffer
		Out->GroupAABBBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(4, 6 * InstanceCount), TEXT("Hair.Transient.GroupAABB"));
		Out->GroupAABBSRV = GraphBuilder.CreateSRV(Out->GroupAABBBuffer, PF_R32_SINT);

		// *4u* elements for storing DispatchCount.xyz and .w which contains the original number of items
		Out->IndirectDispatchArgsBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc(4u * InstanceCount), TEXT("Hair.Transient.IndirectDispatchArgs"));
		Out->IndirectDispatchArgsSRV = GraphBuilder.CreateSRV(Out->IndirectDispatchArgsBuffer);
	}

	return Out;
}

void FHairStrandsSceneExtension::Add(FHairStrandsInstance* Proxy)
{
	if (Proxy)
	{
		const int32 PackedIndex = HairStrandsSceneData.RegisteredProxies.Add(TRefCountPtr<FHairStrandsInstance>(Proxy));
		Proxy->RegisteredIndex = PackedIndex;
	}
}

void FHairStrandsSceneExtension::Remove(FHairStrandsInstance* Proxy)
{
	if (Proxy)
	{
		int32 ProxyIndex = Proxy->RegisteredIndex;
		if (HairStrandsSceneData.RegisteredProxies.IsValidIndex(ProxyIndex))
		{
			HairStrandsSceneData.RegisteredProxies.RemoveAtSwap(ProxyIndex);
		}

		Proxy->RegisteredIndex = -1;
		if (HairStrandsSceneData.RegisteredProxies.IsValidIndex(ProxyIndex))
		{
			HairStrandsSceneData.RegisteredProxies[ProxyIndex]->RegisteredIndex = ProxyIndex;
		}
	}
}
