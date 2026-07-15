// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshTypes.h"
#include "HLSLTypeAliases.h"
#include "Shared/DynamicWindCommon.h"
#include "DynamicWindParameters.h"
#include "Skinning/SkinningTransformProvider.h"
#include "SkinningSceneExtensionProxy.h"
#include "SkinningDefinitions.h"
#include "RenderGraphResources.h"
#include "Animation/TransformProviderData.h"

#include "DynamicWindStats.h"

class USkeleton;
class FSceneInterface;
class UDynamicWindSkeletalData;

#define DYNAMIC_WIND_DEBUG_SKELETON_NAMES (UE_BUILD_DEBUG | UE_BUILD_DEVELOPMENT)

class FDynamicWindTransformProvider
{
public:
	explicit FDynamicWindTransformProvider(FScene& InScene);
	FDynamicWindTransformProvider() = delete;
	~FDynamicWindTransformProvider();

	bool Register();
	bool Unregister();

	static FDynamicWindTransformProvider* FindForScene(const FSceneInterface* Scene);

	void RegisterProxy(
		FInstancedSkinningSceneExtensionProxy* ExtensionProxy,
		const UDynamicWindSkeletalData* InSkeletalData,
		uint32 MaxActiveInstances = 0);

	void UnregisterProxy(FInstancedSkinningSceneExtensionProxy* ExtensionProxy);

	/** Register a component primitive id against an asset's per-instance state. Render-thread only.
	 *  No-op if no asset state exists yet for AssetUniqueId. */
	void AddComponentId(uint32 AssetUniqueId, FPrimitiveComponentId ComponentId);
	void RemoveComponentId(uint32 AssetUniqueId, FPrimitiveComponentId ComponentId);

	int32 UpdateParameters(const FDynamicWindParameters& Parameters);
	void SetForces(TArray<FDynamicWindForce>&& InForces);
	void SetPushCapsules(TArray<FDynamicWindPushCapsule>&& InCapsules);

	float GetBlendedWindAmplitude() const;

private:
	using FBoneDataBuffer = TPersistentByteAddressBuffer<FDynamicWindBoneData>;
	using FBoneDataUploader = TByteAddressBufferScatterUploader<FDynamicWindBoneData>;
	using FLeafPathBuffer = TPersistentByteAddressBuffer<uint32>;
	using FLeafPathUploader = TByteAddressBufferScatterUploader<uint32>;

	struct FAssetKey
	{
		uint32 AssetUniqueId = 0;

		bool operator==(const FAssetKey& Other) const
		{
			return AssetUniqueId == Other.AssetUniqueId;
		}

		friend uint32 GetTypeHash(const FAssetKey& Key)
		{
			return Key.AssetUniqueId;
		}
	};

	class FProxyUserData : public FInstancedSkinningSceneExtensionProxyUserData
	{
	public:
		int32 AssetEntryIndex = INDEX_NONE;
	};

	struct FAssetEntry
	{
		uint64 UserDataHash = 0;
		uint32 NumBones = 0;
		uint32 NumLeafBones = 0;
		uint32 PathBufferSlot = 0;
		uint32 PathBufferSize = 0;
		uint32 ReferenceCount = 0;
		uint32 CardinalStateBase = ~uint32(0);
		uint32 CardinalStateCount = 0;
		float AssetSphereRadius = 0.f;
		bool bIsNanite = false;
		bool bCardinalStateFresh = true;
	#if DYNAMIC_WIND_DEBUG_SKELETON_NAMES
		FName SkeletonName;
	#endif

		FDynamicWindSkeletonData Data;
		TArray<FDynamicWindBoneData> PendingBoneData;
		TArray<uint32>               PendingLeafPathData;
	};

	void ProvideTransforms(FSkinningTransformProvider::FProviderContext& Context);

	FRDGTextureRef RegisterWindTexture(FRDGBuilder& GraphBuilder, FSamplerStateRHIRef& OutSampler) const;

	void FlushPendingUploads(
		FRDGBuilder& GraphBuilder,
		FRDGBufferRef& OutBoneDataBufferRDG,
		FRDGBufferRef& OutLeafPathBufferRDG);

	static void BuildLeafBonePathData(
		const FReferenceSkeleton& RefSkeleton,
		const FSkeletalMeshUnifiedBoneIndices* UnifiedIndices,
		TArray<uint32>& OutPackedData,
		uint32& OutNumLeafBones);

	void WriteBoneDataForSkeleton(
		FAssetEntry& AssetEntry,
		const UDynamicWindSkeletalData* Data,
		const FReferenceSkeleton& RefSkeleton,
		uint32 NumBonesInSkeleton);

	void BuildSkeletonDataAndIndex(
		TArrayView<UE::HLSL::FDynamicWindSkeletonData> OutSkeletonData,
		TMap<uint32, int32>& OutAssetIdToHeaderIndex) const;

private:
	FScene& Scene;

	TMap<FAssetKey, FAssetEntry> AssetLookup;
	TSet<FAssetKey> DirtyAssets;

	const FAssetEntry* FindAssetEntry(uint32 AssetUniqueId) const
	{
		return AssetLookup.Find(FAssetKey{ AssetUniqueId });
	}

	FSpanAllocator BoneDataAllocator;
	FBoneDataBuffer BoneDataBuffer;

	FSpanAllocator LeafPathAllocator;
	FLeafPathBuffer LeafPathBuffer;

	TRefCountPtr<FRDGPooledBuffer> BendStateBuffer;
	TRefCountPtr<FRDGPooledBuffer> WorldStateBuffer;
	FSpanAllocator BoneStateAllocator;

	struct FState
	{
		TRefCountPtr<FRDGPooledBuffer> TrackSlotsBuffer;
		TRefCountPtr<FRDGPooledBuffer> HashTableBuffer;
		TRefCountPtr<FRDGPooledBuffer> FreeListBuffer;

		FSpanAllocator SlotPoolAllocator;
		FSpanAllocator FreeListSpaceAllocator;
		FSpanAllocator HashSpaceAllocator;

		struct FAssetStateEntry
		{
			FDynamicWindAssetInfo Info;
			FAssetKey AssetKey;
			uint32 RefCount = 0;
		};

		TSparseArray<FAssetStateEntry> AssetStateEntries;
		TMap<FAssetKey, int32> AssetKeyToIndex;

		/** Component ids registered per asset. Lifetime is independent of FAssetStateEntry:
		 *  components can register before the render proxy creates the asset state, and the
		 *  set may outlive the asset state when the last proxy unregisters mid-frame. */
		TMap<FAssetKey, TSet<FPrimitiveComponentId>> ComponentIdsByAsset;

		using FAssetInfoBuffer = TPersistentStructuredBuffer<FDynamicWindAssetInfo>;
		using FAssetInfoUploader = TStructuredBufferScatterUploader<FDynamicWindAssetInfo>;
		FAssetInfoBuffer AssetInfosBuffer{1, TEXT("DynamicWind.AssetInfos")};
		TUniquePtr<FAssetInfoUploader> AssetInfoUploader;

		TArray<int32> PendingSeeds;

		/** Slot ranges that need a GPU-side ALIVE clear before the next Sweep/Reconcile pass.
		 *  Queued at both register time (fresh asset init) and unregister time (purge stale
		 *  ALIVE flags before the slot range gets reused). Each entry is (SlotPoolBaseOffset,
		 *  MaxActiveInstances). Stored as raw ranges rather than asset indices so unregister
		 *  can queue after the AssetStateEntry is gone. */
		TArray<TPair<uint32, uint32>> PendingSlotClears;

		float ShedBandPhase[DYNAMIC_WIND_NUM_SHED_BANDS] = {};

		TSet<const FInstancedSkinningSceneExtensionProxy*> Primitives;
	};
	FState State;

#if STATS
	DynamicWind::Stats::FState StatsState;
#endif

	FDynamicWindParameters WindParameters = {};

	TArray<FDynamicWindForce> Forces;
	TArray<FDynamicWindPushCapsule> PushCapsules;

	uint64 LastSimulatedFrameNumber = 0u;

	// Resolves per-frame wind speed / amplitude with CVar overrides and rate-of-change
	// smoothing on the amplitude. State is encapsulated so the smoothing is applied
	// exactly once per frame regardless of broadcast count.
	struct FWindParameterResolver
	{
		void Resolve(uint64 CurrentFrame, float DeltaSeconds, const FDynamicWindParameters& Parameters, float& OutWindSpeed, float& OutWindAmplitude);
		float GetBlendedAmplitude() const { return BlendedAmplitude; }

	private:
		float BlendedAmplitude = -1.0f;
		uint64 LastResolvedFrame = 0u;
		float CachedSpeed = 0.0f;
		float CachedAmplitude = 0.0f;
	};
	FWindParameterResolver WindResolver;

	bool bIsRegistered = false;

	static TMap<const FScene*, FDynamicWindTransformProvider*> SceneProviderMap;
};