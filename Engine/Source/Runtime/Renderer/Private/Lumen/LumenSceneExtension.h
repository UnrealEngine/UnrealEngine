// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "ScenePrimitiveId.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"

class FLumenSceneData;
class FLumenSceneExtension;
class FPrimitiveSceneInfo;
class FSceneViewState;
class FViewInfo;

struct FLumenSceneDataKey
{
	uint32 ViewUniqueId;		// Zero if not view specific
	uint32 GPUIndex;			// INDEX_NONE if not GPU specific

	friend FORCEINLINE bool operator == (const FLumenSceneDataKey& A, const FLumenSceneDataKey& B)
	{
		return A.ViewUniqueId == B.ViewUniqueId && A.GPUIndex == B.GPUIndex;
	}

	friend FORCEINLINE uint32 GetTypeHash(const FLumenSceneDataKey& Key)
	{
		return HashCombine(GetTypeHash(Key.ViewUniqueId), GetTypeHash(Key.GPUIndex));
	}
};

typedef TMap<FLumenSceneDataKey, FLumenSceneData*> FLumenSceneDataMap;

class FLumenSceneDataIterator
{
public:
	FLumenSceneDataIterator(const FLumenSceneExtension& InLumenSceneExtension);
	FLumenSceneDataIterator& operator++();

	FORCEINLINE explicit operator bool() const { return LumenSceneData != nullptr; }
	FORCEINLINE bool operator !() const { return LumenSceneData == nullptr; }
	FORCEINLINE FLumenSceneData* operator->() const { return LumenSceneData; }
	FORCEINLINE FLumenSceneData& operator*() const { return *LumenSceneData; }

private:
	FLumenSceneData* LumenSceneData;
	FLumenSceneDataMap::TConstIterator NextSceneData;
};

/** Owns the Lumen scene data (default plus per-view/GPU variants) and tracks the scene primitives in them, driven by the SceneData dirty state. */
class FLumenSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FLumenSceneExtension);
	UE_NONCOPYABLE(FLumenSceneExtension)
public:
	using FPrimitiveGroupIndexArray = TArray<int32, TInlineAllocator<1>>;

	explicit FLumenSceneExtension(FScene& InScene);
	virtual ~FLumenSceneExtension() override;

	// ISceneExtension API
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual void InitExtension(FScene& InScene) override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	// end ISceneExtension

	void InvalidateSurfaceCacheForPrimitive(FPrimitiveSceneInfo* InPrimitive);
	FLumenSceneData* FindLumenSceneData(uint32 ViewKey, uint32 GPUIndex) const;
	void RemoveViewLumenSceneData_RenderThread(FSceneViewState* ViewState);

	FLumenSceneDataIterator GetLumenSceneDataIterator() const
	{
		return FLumenSceneDataIterator(*this);
	}

	TConstArrayView<int32> GetPrimitiveGroupIndices(SceneData::FPrimitiveId ScenePrimitiveId) const
	{
		if (ScenePrimitiveId.IsValid() && PrimitiveGroupIndices.Contains(ScenePrimitiveId))
		{
			return PrimitiveGroupIndices[ScenePrimitiveId];
		}
		return TConstArrayView<int32>();
	}

private:

	void AddPrimitive(FPrimitiveSceneInfo* InPrimitive);
	void UpdatePrimitive(FPrimitiveSceneInfo* InPrimitive);
	void RemovePrimitive(FPrimitiveSceneInfo* InPrimitive, FScenePrimitiveDataRenderer::TWriteViewSparse<FPrimitiveGroupIndexArray>& PrimitiveGroupIndicesRW);
public:
	FLumenSceneData* DefaultLumenSceneData = nullptr;
	FLumenSceneDataMap PerViewOrGPULumenSceneData;

	/** Maps regular landscape component IDs to their Nanite proxies. */
	TMap<FPrimitiveComponentId, FPrimitiveSceneInfo*> LandscapeToNaniteProxyMap;

	class FUpdater;

	/**
	 * Indices into FLumenSceneData::PrimitiveGroups. Either one entry for the whole primitive or one per instance,
	 * depending on how it was split, and entries from several Lumen scenes are concatenated. Read through
	 * FLumenSceneData::GetMeshCardsIndex, which clamps the instance index accordingly.
	 */
	FScenePrimitiveData::TDataArraySparse<FPrimitiveGroupIndexArray> PrimitiveGroupIndices;
};

namespace Lumen
{
	/** Never returns null: FLumenSceneExtension::FindLumenSceneData falls back to the always-allocated default scene data. */
	FLumenSceneData& GetLumenSceneData(const FScene& Scene, const FViewInfo& View);
}
