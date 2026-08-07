// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "Engine/SkeletalMesh.h"
#include "EngineDefines.h"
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
		TInterval<uint32> ActiveInstances);

	void UnregisterProxy(FInstancedSkinningSceneExtensionProxy* ExtensionProxy);

	void AddComponentId(uint32 AssetUniqueId, FPrimitiveComponentId ComponentId);
	void RemoveComponentId(uint32 AssetUniqueId, FPrimitiveComponentId ComponentId);

	int32 UpdateParameters(const FDynamicWindParameters& Parameters);
	void SetForces(TArray<FDynamicWindForce>&& InForces);
	void SetPushCapsules(TArray<FDynamicWindPushCapsule>&& InCapsules);

	float GetBlendedWindAmplitude() const;

	const TArray<FDynamicWindForce>& GetForces() const
	{
		return Forces;
	}

	uint32 GetNumTrackSlots() const
	{
		return uint32(State.SlotPoolAllocator.GetMaxSize());
	}

	TRefCountPtr<FRDGPooledBuffer> GetTrackSlotsPooledBuffer() const
	{
		return State.TrackSlotsBuffer;
	}

	TRefCountPtr<FRDGPooledBuffer> GetBendStatePooledBuffer() const
	{
		return BendStateBuffer;
	}

	TRefCountPtr<FRDGPooledBuffer> GetWorldStatePooledBuffer() const
	{
		return WorldStateBuffer;
	}

	FRDGBufferRef RegisterBoneDataBuffer(FRDGBuilder& GraphBuilder)
	{
		return BoneDataBuffer.Register(GraphBuilder);
	}

#if UE_ENABLE_DEBUG_DRAWING
	FRDGBufferRef RegisterDebugBoneDataBuffer(FRDGBuilder& GraphBuilder)
	{
		return DebugBoneDataBuffer.Register(GraphBuilder);
	}
#endif

	struct FDebugAssetDesc
	{
		uint32 AssetInfoIndex = 0;
		uint32 NumBones = 0;
		uint32 BoneDataOffset = 0;
	};

	void GetDebugAssets(TArray<FDebugAssetDesc>& OutAssets) const;

private:
	using FBoneDataBuffer = TPersistentByteAddressBuffer<FDynamicWindBoneData>;
	using FBoneDataUploader = TByteAddressBufferScatterUploader<FDynamicWindBoneData>;
#if UE_ENABLE_DEBUG_DRAWING
	using FDebugBoneDataBuffer = TPersistentByteAddressBuffer<FDynamicWindDebugBoneData>;
	using FDebugBoneDataUploader = TByteAddressBufferScatterUploader<FDynamicWindDebugBoneData>;
#endif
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
		TArray<FDynamicWindBoneData>      PendingBoneData;
		TArray<uint32>                    PendingLeafPathData;
#if UE_ENABLE_DEBUG_DRAWING
		TArray<FDynamicWindDebugBoneData> PendingDebugBoneData;
#endif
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

	// BoneDataAllocator's offsets index both buffers.
	FSpanAllocator BoneDataAllocator;
	FBoneDataBuffer BoneDataBuffer;
#if UE_ENABLE_DEBUG_DRAWING
	FDebugBoneDataBuffer DebugBoneDataBuffer;
#endif

	FSpanAllocator LeafPathAllocator;
	FLeafPathBuffer LeafPathBuffer;

	TRefCountPtr<FRDGPooledBuffer> BendStateBuffer;
	TRefCountPtr<FRDGPooledBuffer> WorldStateBuffer;
	FSpanAllocator BoneStateAllocator;

	struct FState
	{
		TRefCountPtr<FRDGPooledBuffer> TrackSlotsBuffer;
		TRefCountPtr<FRDGPooledBuffer> HashTableBuffer;
		TRefCountPtr<FRDGPooledBuffer> SlotBitmapBuffer;

		FSpanAllocator SlotPoolAllocator;
		FSpanAllocator SlotBitmapAllocator;
		FSpanAllocator HashSpaceAllocator;

		struct FBoneStateChunk
		{
			uint32 StartSlot;
			uint32 BoneStateOffset;
			uint32 NumElements;
		};

		struct FAssetStateEntry
		{
			FDynamicWindAssetInfo Info;
			FAssetKey AssetKey;
			TArray<FBoneStateChunk> BoneStateChunks;
			uint32 RefCount = 0;
			uint32 DemandUnmet = 0;
			uint32 HighWater = INDEX_NONE;
			uint32 MinCommittedSlots = 0;
			uint32 Generation = 0;
			float  TimeBelowTrim = 0.f;
			FSkinningAssetBatchKey BatchKey;
#if UE_ENABLE_DEBUG_DRAWING
			// Only so the tracks HUD can name a row. FAssetKey is a bare uint32, and the mesh is reachable
			// solely at registration, so the name has to be captured there or not at all.
			FName DebugAssetName;
#endif
		};

		TSparseArray<FAssetStateEntry> AssetStateEntries;
		TMap<FAssetKey, int32> AssetKeyToIndex;
		TMap<FAssetKey, TSet<FPrimitiveComponentId>> ComponentIdsByAsset;

		using FAssetInfoBuffer = TPersistentStructuredBuffer<FDynamicWindAssetInfo>;
		using FAssetInfoUploader = TStructuredBufferScatterUploader<FDynamicWindAssetInfo>;
		FAssetInfoBuffer AssetInfosBuffer{1, TEXT("DynamicWind.AssetInfos")};
		TUniquePtr<FAssetInfoUploader> AssetInfoUploader;

		FSpanAllocator BoneBlockMapAllocator;
		using FBoneBlockMapBuffer = TPersistentStructuredBuffer<uint32>;
		using FBoneBlockMapUploader = TStructuredBufferScatterUploader<uint32>;
		FBoneBlockMapBuffer BoneBlockMapBuffer{1, TEXT("DynamicWind.BoneBlockMap")};
		TUniquePtr<FBoneBlockMapUploader> BoneBlockMapUploader;

		TArray<int32> PendingSeeds;
		TArray<TPair<uint32, uint32>> PendingSlotClears;
		TSet<int32> PendingInfoUploads;
		TMap<FAssetKey, TPair<uint64, FSkinningAssetBatchKey>> PendingOverrideRemoval;

		uint32 NextGeneration = 0;

		float ShedBandPhase[DYNAMIC_WIND_NUM_SHED_BANDS] = {};

		TSet<const FInstancedSkinningSceneExtensionProxy*> Primitives;
	};
	FState State;

#if STATS
	DynamicWind::Stats::FState StatsState;
#endif

	struct FPendingDemandReadback
	{
		TUniquePtr<FRHIGPUBufferReadback> Readback;
		int32 Stride;
		TArray<uint32> Generations;

		FPendingDemandReadback(TUniquePtr<FRHIGPUBufferReadback>&& InReadback, int32 InStride)
			: Readback(MoveTemp(InReadback)), Stride(InStride)
		{}
	};
	TArray<FPendingDemandReadback> PendingDemandReadbacks;

	void PerAssetDemandDrainReadbacks();

	/** Copies pool occupancy and per-asset demand into an immutable snapshot for the on-screen readout.
	 *  Render thread; the HUD draws it on the game thread a frame later. No-ops when the HUD is off. */
	void PublishTracksSnapshot();
	void ProcessPendingOverrideRemovals();

	void AllocCommittedChunks(FState::FAssetStateEntry& Entry, uint32 FromCommitted, uint32 ToCommitted, uint32 NumBones);

	void ReconcileAssetState(float DeltaSeconds);

	void EnqueueDemandReadback(FRDGBuilder& GraphBuilder, FRDGBufferRef PerAssetDemandRDG);

	FDynamicWindParameters WindParameters = {};

	TArray<FDynamicWindForce> Forces;
	TArray<FDynamicWindPushCapsule> PushCapsules;

	uint64 LastSimulatedFrameNumber = 0u;

	struct FWindParameterResolver
	{
		void Resolve(uint64 CurrentFrame, float DeltaSeconds, const FDynamicWindParameters& Parameters, float& OutWindSpeed, float& OutWindAmplitude);
		float GetBlendedAmplitude() const { return BlendedAmplitude; }

	private:
		float BlendedSpeed = -1.0f;
		float BlendedAmplitude = -1.0f;
		uint64 LastResolvedFrame = 0u;
		float CachedSpeed = 0.0f;
		float CachedAmplitude = 0.0f;
	};
	FWindParameterResolver WindResolver;

	bool bIsRegistered = false;

	static TMap<const FScene*, FDynamicWindTransformProvider*> SceneProviderMap;
};