// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StaticMeshBatch.h"

FStaticMeshBatch::FStaticMeshBatch(FPrimitiveSceneInfo* InPrimitiveSceneInfo, const FMeshBatch& InMesh, FHitProxyId InHitProxyId)
	: FMeshBatch(InMesh)
	, PrimitiveSceneInfo(InPrimitiveSceneInfo)
	, Id(INDEX_NONE)
{
	BatchHitProxyId = InHitProxyId;
}

FStaticMeshBatch::~FStaticMeshBatch()
{
	// The scene-wide static mesh id is owned by FStaticMeshSceneExtension: registered in
	// AddStaticMeshes and released in RemoveStaticMeshes before the batch is destroyed.
	check(Id == INDEX_NONE);
}


FStaticMeshBatchRelevance::FStaticMeshBatchRelevance(
	const FStaticMeshBatch& StaticMesh, 
	float InScreenSize, 
	bool InbSupportsCachingMeshDrawCommands, 
	bool InbUseSkyMaterial, 
	bool bInUseSingleLayerWaterMaterial, 
	bool bInUseAnisotropy, 
	bool bInSupportsNaniteRendering, 
	bool bInSupportsGPUScene, 
	bool bInUseForWaterInfoTextureDepth, 
	bool bInUseForLumenSceneCapture, 
	uint8 InDecalRenderTargetModeMask,
	ERHIFeatureLevel::Type FeatureLevel)
	: Id(StaticMesh.Id)
	, ScreenSize(InScreenSize)
	, NumElements(StaticMesh.Elements.Num())
	, UnsignedLODIndex(StaticMesh.LODIndex)
	, bInvalidLODIndex(StaticMesh.LODIndex < 0)
	, bDitheredLODTransition(StaticMesh.bDitheredLODTransition)
	, bSelectable(StaticMesh.bSelectable)
	, CastShadow(StaticMesh.CastShadow)
	, bUseForMaterial(StaticMesh.bUseForMaterial)
	, bUseForDepthPass(StaticMesh.bUseForDepthPass)
	, bUseAsOccluder(StaticMesh.bUseAsOccluder)
	, bUseSkyMaterial(InbUseSkyMaterial)
	, bUseSingleLayerWaterMaterial(bInUseSingleLayerWaterMaterial)
	, bUseHairStrands(StaticMesh.UseForHairStrands(FeatureLevel))
	, bUseAnisotropy(bInUseAnisotropy)
	, bOverlayMaterial(StaticMesh.bOverlayMaterial)
	, bRenderToVirtualTexture(StaticMesh.bRenderToVirtualTexture)
	, RuntimeVirtualTextureMaterialType(StaticMesh.RuntimeVirtualTextureMaterialType)
	, bSupportsCachingMeshDrawCommands(InbSupportsCachingMeshDrawCommands)
	, bSupportsNaniteRendering(bInSupportsNaniteRendering)
	, bSupportsGPUScene(bInSupportsGPUScene)
	, bUseForWaterInfoTextureDepth(bInUseForWaterInfoTextureDepth)
	, bUseForLumenSceneCapture(bInUseForLumenSceneCapture)
	, DecalRenderTargetModeMask(InDecalRenderTargetModeMask)
{
	check(GetLODIndex() == StaticMesh.LODIndex);
}
