// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformable/Asset/DeformableAssetThumbnailRenderer.h"

#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "Rendering/SkeletalMeshRenderData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableAssetThumbnailRenderer)

bool UDeformableAssetThumbnailRenderer::CanVisualizeAsset(UObject* Object)
{
	// Render only when the asset has buildable LODs; un-built assets fall back to the static class icon
	// to avoid a crash inside CreateRenderState (TArray bounds check on per-LOD ExternalMorphWeights).
	const UDeformableAsset* const DeformableAsset = Cast<UDeformableAsset>(Object);
	if (!DeformableAsset)
	{
		return false;
	}
	const FSkeletalMeshRenderData* const RenderData = DeformableAsset->GetResourceForRendering();
	return RenderData != nullptr && RenderData->LODRenderData.Num() > 0;
}

TSubclassOf<USkinnedMeshComponent> UDeformableAssetThumbnailRenderer::GetPreviewComponentClass() const
{
	return UDeformableComponent::StaticClass();
}
