// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracing/RayTracingSceneExtension.h"

#if RHI_RAYTRACING

#include "ScenePrivate.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "RenderUtils.h"

IMPLEMENT_SCENE_EXTENSION(FRayTracingSceneExtension);

FRayTracingSceneExtension::FRayTracingSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
{
	DynamicGeometryUpdateManager = MakePimpl<FRayTracingDynamicGeometryUpdateManager>();
}

bool FRayTracingSceneExtension::ShouldCreateExtension(FScene& Scene)
{
	return IsRayTracingAllowed();
}

void FRayTracingSceneExtension::ConsumeDirtyCachedRayTracingData(TConstArrayView<FPrimitiveSceneInfo*> AdditionalSceneInfos, TArray<FPrimitiveSceneInfo*, SceneRenderingAllocator>& OutSceneInfos)
{
	SCOPED_NAMED_EVENT(FRayTracingSceneExtension_ConsumeDirtyCachedRayTracingData, FColor::Emerald);

	check(IsInRenderingThread());

	// Merging both sources into the dirty bits removes duplicates, since caching a primitive that is already cached isn't allowed.
	for (FPrimitiveSceneInfo* SceneInfo : AdditionalSceneInfos)
	{
		CachedRayTracingData.MarkDirty(SceneInfo->GetPersistentIndex());
	}

	OutSceneInfos.Reserve(OutSceneInfos.Num() + AdditionalSceneInfos.Num());

	for (TConstSetBitIterator<> BitIt(CachedRayTracingData.DirtyBits); BitIt; ++BitIt)
	{
		const int32 PrimitiveIndex = Scene.GetPrimitiveIndex(FPersistentPrimitiveIndex{ BitIt.GetIndex() });

		if (PrimitiveIndex != INDEX_NONE)
		{
			OutSceneInfos.Add(Scene.Primitives[PrimitiveIndex]);
		}
	}

	CachedRayTracingData.Reset();
}

#endif // RHI_RAYTRACING
