// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshTypes.h"
#include "HLSLTypeAliases.h"
#include "Shared/DynamicWindCommon.h"
#include "DynamicWindParameters.h"
#include "Skinning/SkinningTransformProvider.h"
#include "SkinningDefinitions.h"
#include "RenderGraphResources.h"
#include "Animation/TransformProviderData.h"

class USkeleton;
class FSceneInterface;
class UDynamicWindSkeletalData;
struct FDynamicWindRenderData;

#define DYNAMIC_WIND_TRANSFORM_PROVIDER_GUID 0xDFD4874B, 0xEE57466D, 0x883D6419, 0xAFE99EAC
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

	void RegisterProxy(const FSkinningSceneExtensionProxy* ExtensionProxy, const UDynamicWindSkeletalData* InSkeletalData);
	void UnregisterProxy(const FSkinningSceneExtensionProxy* ExtensionProxy);
	int32 UpdateParameters(const FDynamicWindParameters& Parameters);
	void SetForces(TArray<FDynamicWindForce>&& InForces);
	void SetPushCapsules(TArray<FDynamicWindPushCapsule>&& InCapsules);

	float GetBlendedWindAmplitude() const;

	/** Per-DataInstance render-side state lookup. Populated by FDynamicWindDataProxy on
	 *  CreateRenderThreadResources via the DataInstance UObject UniqueID; consumed at dispatch
	 *  time so each batch's track slots can be filled with per-instance yaw and forces.
	 */
	void RegisterDataInstanceRenderData(uint32 DataInstanceUniqueId, FDynamicWindRenderData* RenderData);
	void UnregisterDataInstanceRenderData(uint32 DataInstanceUniqueId);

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

	struct FAssetEntry
	{
		uint64 UserDataHash = 0;
		uint32 NumBones = 0;
		uint32 NumLeafBones = 0;
		uint32 PathBufferSlot = 0;
		uint32 PathBufferSize = 0;
		uint32 ReferenceCount = 0;

		// Asset-space bounds sphere radius. Multiplied by per-instance max axis scale
		// to derive a world-space cull radius for the per-track force list.
		float AssetSphereRadius = 0.f;

		// Cardinal sim state region in BoneStateBuffer (8 directionality slices × NumBones).
		// Newly-promoted tracks read their first-frame state from this region to seed in.
		uint32 CardinalStateBase  = ~uint32(0);
		uint32 CardinalStateCount = 0;
		bool bCardinalStateFresh = true;
	#if DYNAMIC_WIND_DEBUG_SKELETON_NAMES
		FName SkeletonName;
	#endif

		FDynamicWindSkeletonData Data;
		TArray<FDynamicWindBoneData> PendingBoneData;
		TArray<uint32>               PendingLeafPathData;
	};

	void ProvideTransforms(FSkinningTransformProvider::FProviderContext& Context);

	/** Drain DirtyAssets: copy each entry's stashed PendingBoneData / PendingLeafPathData
	 *  into local uploaders and flush to the persistent buffers. When nothing was dirty
	 *  the corresponding buffer is re-registered with the graph unchanged. */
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

	// Persistent global bone-state buffer for the spring-mass integrator. Sized to fit
	// all active (track, bone) pairs across all DataInstances. Resized via ResizeBufferIfNeeded.
	// Slot offsets are allocated per-track at activation time and held until deactivation,
	// so spring state survives unrelated track add/remove activity in other DataInstances.
	TRefCountPtr<FRDGPooledBuffer> BendStateBuffer;
	TRefCountPtr<FRDGPooledBuffer> WorldStateBuffer;
	FSpanAllocator BoneStateAllocator;

	// Per-DataInstance render-side state. Refcounted by FDynamicWindDataProxy: multiple
	// ISKM proxies can share a DataInstance; the entry survives until the last proxy
	// unregisters. Indexed by DataInstance UObject UniqueID.
	struct FInstanceData
	{
		FDynamicWindRenderData* RenderData = nullptr;
		uint32 RefCount = 0;
		uint32 NumBonesPerTrack = 0;
		TArray<uint32> TrackStateOffsets;
	};

	static constexpr uint32 DynamicWindInvalidStateOffset = ~uint32(0);
	TMap<uint32, FInstanceData> InstanceDatas;

	FDynamicWindParameters WindParameters = {};

	TArray<FDynamicWindForce> Forces;
	TArray<FDynamicWindPushCapsule> PushCapsules;

	uint64 LastSimulatedFrameNumber = 0u;

	float BlendedWindAmplitude = -1.0f;

	bool bIsRegistered = false;

	static TMap<const FScene*, FDynamicWindTransformProvider*> SceneProviderMap;
};