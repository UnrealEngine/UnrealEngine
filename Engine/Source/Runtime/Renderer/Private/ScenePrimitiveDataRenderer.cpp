// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ScenePrimitiveDataRenderer.h"
#include "InstanceDataSceneProxy.h"
#include "LightingAttachmentGroupSceneExtension.h"
#include "ScenePrivate.h"

FScenePrimitiveDataRenderer::FScenePrimitiveDataRenderer(SceneData::FLifetimeDomain& InLifetimeDomain)
	: FScenePrimitiveDataEngine(InLifetimeDomain)
	, GPUSceneDirty(*this, TEXT("GPUSceneDirty"))
	, PendingAddStaticMeshes(*this, TEXT("PendingAddStaticMeshes"))
	, PendingAddToScene(*this, TEXT("PendingAddToScene"))
	, IsDrawnChanged(*this, TEXT("IsDrawnChanged"))
	, LightingChannelMask(*this, TEXT("LightingChannelMask"))
	, PrimitivesNeedingStaticMeshUpdate(*this, TEXT("PrimitivesNeedingStaticMeshUpdate"))
	, PrimitivesNeedingUniformBufferUpdate(*this, TEXT("PrimitivesNeedingUniformBufferUpdate"))
	, SceneInfos(*this)
	, PrimitiveSceneProxies(*this)
	, Transforms(*this)
	, PrimitiveBounds(*this)
	, CustomOcclusionBounds(*this)
	, CustomOcclusionBoundsSlacks(*this)
	, OcclusionFlags(*this)
	, PrimitiveFlagsCompact(*this)
	, PrimitiveComponentIds(*this)
	, VisibilityIds(*this)
	, AlwaysVisible(*this)
	, InstanceData(*this)
{
}

const FInstanceSceneDataBuffers* FPrimitiveInstanceData::GetDataBuffers() const
{
	if (BuffersInternal == nullptr)
	{
		return nullptr;
	}

	if (UpdateTaskInfo)
	{
		UpdateTaskInfo->WaitForUpdateCompletion();
	}

	return BuffersInternal;

}

FInstanceDataBufferHeader FPrimitiveInstanceData::GetHeader() const
{
	if (BuffersInternal == nullptr)
	{
		return FInstanceDataBufferHeader::SinglePrimitiveHeader;
	}

	if (UpdateTaskInfo)
	{
		return UpdateTaskInfo->GetHeader();
	}

	return BuffersInternal->GetHeader();
}


void UpdatePrimitiveOcclusionFlags(const FScene& Scene, SceneData::FPrimitiveId ScenePrimitiveId, FScenePrimitiveData::TReadViewDirect<FPrimitiveSceneProxy*>& PrimitiveSceneProxies, FScenePrimitiveData::TWriteViewDirect<uint8>& OcclusionFlagsRW)
{
	check(ScenePrimitiveId.IsValid());

	const FPrimitiveSceneProxy* Proxy = PrimitiveSceneProxies[ScenePrimitiveId];

	uint8 OcclusionFlags = EOcclusionFlags::None;
	// First person primitives potentially deform the geometry outside of its bounds in a view dependent way. They are very unlikely to be occluded anyways,
	// so to avoid falsely culling them, it is better to simply don't occlusion cull them at all.
	if (Proxy->CanBeOccluded() && !Proxy->IsFirstPerson())
	{
		OcclusionFlags |= EOcclusionFlags::CanBeOccluded;
	}
	if (Proxy->HasSubprimitiveOcclusionQueries())
	{
		OcclusionFlags |= EOcclusionFlags::HasSubprimitiveQueries;
	}
	if (Proxy->AllowApproximateOcclusion()
		// Allow approximate occlusion if attached, even if the parent does not have bLightAttachmentsAsGroup enabled
		|| Scene.GetExtension<FLightingAttachmentGroupSceneExtension>().GetLightingAttachment(ScenePrimitiveId).RootId.IsValid())
	{
		OcclusionFlags |= EOcclusionFlags::AllowApproximateOcclusion;
	}
	if (Proxy->GetVisibilityId() >= 0)
	{
		OcclusionFlags |= EOcclusionFlags::HasPrecomputedVisibility;
	}
	if (Proxy->IsForceHidden())
	{
		OcclusionFlags |= EOcclusionFlags::IsForceHidden;
	}
	if (Proxy->CanBeHiddenByRuntimeVirtualTexture())
	{
		OcclusionFlags |= EOcclusionFlags::CanBeHiddenByRuntimeVirtualTexture;
	}

	OcclusionFlagsRW[ScenePrimitiveId] = OcclusionFlags;
}