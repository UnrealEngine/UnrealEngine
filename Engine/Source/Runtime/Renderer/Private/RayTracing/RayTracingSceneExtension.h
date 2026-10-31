// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

#include "SceneExtensions.h"
#include "PersistentPrimitiveIndex.h"
#include "SceneRenderingAllocator.h"
#include "RayTracing/RayTracingScene.h"
#include "Templates/PimplPtr.h"

class FPrimitiveSceneInfo;
class FRayTracingDynamicGeometryUpdateManager;

class FRayTracingSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FRayTracingSceneExtension);

public:
	explicit FRayTracingSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& Scene);

	FRayTracingScene& GetHeterogeneousVolumesRayTracingScene()
	{
		return HeterogeneousVolumesRayTracingScene;
	}

	FRayTracingDynamicGeometryUpdateManager* GetDynamicGeometryUpdateManager()
	{
		return DynamicGeometryUpdateManager.Get();
	}

	/**
	 * Primitives whose cached ray tracing data was removed and must be re-cached during the next scene update, indexed by persistent primitive index.
	 * Stand-in for FScenePrimitiveData::FDataArrayDirty, which doesn't exist in this branch. Render thread only.
	 */
	class FCachedRayTracingDataDirty
	{
	public:
		void MarkDirty(FPersistentPrimitiveIndex PersistentIndex)
		{
			checkf(PersistentIndex.IsValid() && PersistentIndex.Index < DirtyBits.Num(), TEXT("Invalid persistent primitive index %d (max %d)"), PersistentIndex.Index, DirtyBits.Num());
			DirtyBits[PersistentIndex.Index] = true;
		}

		void ClearDirty(FPersistentPrimitiveIndex PersistentIndex)
		{
			if (PersistentIndex.IsValid() && PersistentIndex.Index < DirtyBits.Num())
			{
				DirtyBits[PersistentIndex.Index] = false;
			}
		}

		// Must be kept in sync with the persistent primitive index range of the scene.
		void SetMaxPersistentPrimitiveIndex(int32 MaxPersistentPrimitiveIndex)
		{
			DirtyBits.SetNum(MaxPersistentPrimitiveIndex, false);
		}

		void Reset()
		{
			DirtyBits.SetRange(0, DirtyBits.Num(), false);
		}

	private:
		friend class FRayTracingSceneExtension;

		TBitArray<> DirtyBits;
	};

	FCachedRayTracingDataDirty CachedRayTracingData;

	/**
	 * Collects the primitives in CachedRayTracingData plus AdditionalSceneInfos (without duplicates) into OutSceneInfos and clears CachedRayTracingData.
	 * Primitives that were removed from the scene are skipped.
	 */
	void ConsumeDirtyCachedRayTracingData(TConstArrayView<FPrimitiveSceneInfo*> AdditionalSceneInfos, TArray<FPrimitiveSceneInfo*, SceneRenderingAllocator>& OutSceneInfos);

private:
	FRayTracingScene HeterogeneousVolumesRayTracingScene;

	TPimplPtr<FRayTracingDynamicGeometryUpdateManager> DynamicGeometryUpdateManager;
};

#endif // RHI_RAYTRACING
