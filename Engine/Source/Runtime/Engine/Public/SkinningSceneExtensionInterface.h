// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Matrix3x4.h"
#include "RHIShaderPlatform.h"
#include "SkinnedGeometry.h"

#ifndef ENABLE_SKINNING_DEBUG_NAME
#define ENABLE_SKINNING_DEBUG_NAME (UE_BUILD_DEBUG | UE_BUILD_DEVELOPMENT)
#endif

class USkinnedAsset;
class UTransformProviderData;
class FSkeletalMeshObject;
class FSceneInterface;
class FRDGBuilder;
class FRayTracingGeometry;
class FRHIUniformBuffer;
class FRDGPooledBuffer;
struct FRWBuffer;
struct FGPUSkinSceneClothPose;
struct FGPUSkinSceneDeformationInputs;

namespace UE::SkinningCache
{
	/** The skinning cache is enabled on the shader platform and inline skinning shaders are not compiled. */
	ENGINE_API bool IsRequired(EShaderPlatform Platform);

	/** IsRequired, and the platform's vertex shaders load the skinning cache, which instanced skinned meshes need. */
	ENGINE_API bool IsRequiredForInstancedSkinnedMeshes(EShaderPlatform Platform);

	/** r.Skinning.InstanceLOD: instances drawn from or ray traced through the skinning cache select their own LOD. */
	ENGINE_API bool IsInstanceLODActive();

	/** r.GPUSkin.BoneTransformAllocationMode selects the skinning scene extension, with instance LODs active. */
	ENGINE_API bool IsRasterCacheActive();

	/**
	 * r.Skinning.Cache.RayTracing, with instanced skeletal meshes ray traced (r.RayTracing.Geometry.InstancedSkeletalMeshes) and ray tracing allowed.
	 * Individual meshes may still be ineligible, e.g. without a unified bone map or when rendering static.
	 */
	ENGINE_API bool IsRayTracingCacheActive();

#if !UE_BUILD_SHIPPING
	/** One instance's skinned vertices as stored in the skinning cache, read back from the GPU. Positions is empty when the instance reads no entry. */
	struct FPoseReadback
	{
		TArray<FMatrix3x4> BoneTransforms;
		TArray<FMatrix3x4> PreviousBoneTransforms;

		TArray<FVector3f> Positions;
		TArray<FVector3f> PreviousPositions;
		TArray<FVector4f> TangentsX;
		TArray<FVector4f> TangentsZ;

		/** Times a raster LOD's tangents could not be recomputed in a frame (per primitive LOD and frame), over all frames so far. */
		uint64 NumMissingAdjacencies = 0;

		/** Ray traced primitives the scene's skinning cache had no ray tracing view for at the end of a frame, summed over all its frames so far. */
		uint64 NumMissingRayTracingViews = 0;

		/** Entries skinned again by a later plan of a frame that already skinned them, summed over all frames so far. */
		uint64 NumRepeatedSkins = 0;
		int32 LODIndex = INDEX_NONE;

		/** The mesh object's raster and ray traced LODs in the frame the entry was read. */
		int32 RasterLODIndex = INDEX_NONE;
		int32 RayTracedLODIndex = INDEX_NONE;

		/** Whether the primitive's raster draws read the skinning cache in the frame the entry was read; otherwise they skin inline. */
		bool bIsRasterCached = false;

		/** The raster entry's dynamic mesh bounds as culling reads them (integer local space), when the entry has a bounds slot. */
		TOptional<FBox3f> DynamicMeshBounds;
	};
#endif
}

/**
 * Ray tracing geometry skinned for one transform slot (animation index) of an instanced skinned mesh.
 */
struct FSkinningRayTracingSlot
{
	FRayTracingGeometry* Geometry = nullptr;

	/** Binds the tangents from the hit group vertex buffer. Null for evaluated slots. */
	FRHIUniformBuffer* VertexFactoryUniformBuffer = nullptr;

	/** The LOD's positions with material world position offsets applied (float3 per vertex), which Geometry is built from. Null without offsets. */
	FRWBuffer* EvaluatedVertexBuffer = nullptr;

	int32 LODIndex = INDEX_NONE;

	bool IsEvaluated() const
	{
		return EvaluatedVertexBuffer != nullptr;
	}
};

/** Ray tracing cache state of a primitive. Views renderer-owned data; valid until the next scene update. */
struct FSkinningRayTracingView
{
	/** Indexed by slot. Instances of slots without geometry must fall back to static geometry. */
	TConstArrayView<FSkinningRayTracingSlot> Slots;

	/**
	 * Primitive instance indices sorted by slot. Instances of slot S are SlotGroupInstances[SlotGroupOffsets[S], SlotGroupOffsets[S + 1]);
	 * instances of slots out of range are the tail starting at SlotGroupOffsets[Slots.Num()] and always use the static pose.
	 */
	TConstArrayView<uint32> SlotGroupInstances;
	TConstArrayView<uint32> SlotGroupOffsets;

	/** Instances of slots without geometry and of slots out of range, which use the static fallback. */
	TConstArrayView<uint32> StaticPoseInstanceIndices;

	/** Built reference pose of StaticPoseLODIndex for the static pose instances; null when they trace the render data's static geometry. */
	const FRayTracingGeometry* ReferencePoseGeometry = nullptr;

	/** Buffers holding the skinned vertices (positions and tangents) read by hit shaders; each must be registered with the ray tracing instance collector. */
	TConstArrayView<FRDGPooledBuffer*> VertexBuffers;

	int32 StaticPoseLODIndex = INDEX_NONE;

	bool IsValid() const
	{
		return StaticPoseLODIndex != INDEX_NONE;
	}
};

namespace UE::SkinnedGeometry
{
	/**
	 * [RenderThread] The mesh object's current LOD as the skinning cache or a mesh deformer produces it in Scene, or an invalid geometry
	 * when neither does. Valid in every graph of the frame after the scene update.
	 * Skinning cache geometry resolves on the GPU and has no vertices when budget overflow evicted the entry.
	 */
	ENGINE_API FSkinnedGeometry GetSkinnedGeometry(FRDGBuilder& GraphBuilder, FSceneInterface* Scene, const FSkeletalMeshObject* MeshObject);

#if !UE_BUILD_SHIPPING
	/** A mesh object's skinned geometry as consumers read it on the GPU, read back. Positions is empty when the GPU resolves no geometry. */
	struct FReadback
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> PreviousPositions;
		TArray<FVector4f> TangentsX;
		TArray<FVector4f> TangentsZ;

		int32 LODIndex = INDEX_NONE;

		/** The geometry's source, and the source the GPU resolved from it (None when the cache entry is missing or at another LOD). */
		FSkinnedGeometry::ESource Source = FSkinnedGeometry::ESource::None;
		FSkinnedGeometry::ESource ResolvedSource = FSkinnedGeometry::ESource::None;
	};
#endif
}

#if !UE_BUILD_SHIPPING
namespace UE::DeformationInputs
{
	/** One simulated cloth asset's current and previous poses as the skinning scene extension stores them. */
	struct FClothPoseReadback
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FVector3f> PreviousPositions;
		TArray<FVector3f> PreviousNormals;
		FMatrix44f ClothToLocal = FMatrix44f::Identity;
		FMatrix44f PreviousClothToLocal = FMatrix44f::Identity;
		int32 ClothAssetIndex = INDEX_NONE;
		int32 SimulationLODIndex = INDEX_NONE;
	};

	/**
	 * The deformation inputs of a mesh object as the skinning scene extension stores them: the morph deltas of one LOD (empty without morph
	 * deltas) and the cloth poses of the assets that simulated.
	 */
	struct FReadback
	{
		TArray<FVector3f> PositionDeltas;
		TArray<FVector3f> TangentZDeltas;
		TArray<FVector3f> PreviousPositionDeltas;
		TArray<FClothPoseReadback> ClothPoses;
		FVector3f ClothWorldScale = FVector3f::OneVector;
		float ClothBlendWeight = 0.0f;

		int32 LODIndex = INDEX_NONE;
	};
}
#endif

/**
 * Identity of a skinning extension transform allocation. Two primitives sharing
 * the same key share their transform buffer allocation; differing keys produce
 * separate allocations.
 *
 * Identity is (USkinnedAsset, UTransformProviderData) — both are UObjects, so we
 * key on their UniqueIDs. The mesh asset implies skeleton, bone map, storage mode,
 * and Nanite-ness; the provider implies the transform-source pipeline and any
 * provider-instance state. A debug name (mesh asset name) is carried in dev/debug
 * builds for stat output but does not participate in identity.
 */
class FSkinningAssetBatchKey
{
public:
	FSkinningAssetBatchKey() = default;

	/**
	 * Build a key from the inputs available at proxy construction. Centralized so
	 * call sites all produce identical keys without duplicating field-by-field
	 * assignment.
	 */
	static ENGINE_API FSkinningAssetBatchKey Create(const USkinnedAsset* Asset, const UTransformProviderData* Provider);

	uint32 GetAssetUniqueId()    const { return AssetUniqueId; }
	uint32 GetProviderUniqueId() const { return ProviderUniqueId; }

	FName GetDebugName() const
	{
#if ENABLE_SKINNING_DEBUG_NAME
		return DebugName;
#else
		return NAME_None;
#endif
	}

	bool operator==(const FSkinningAssetBatchKey& Other) const
	{
		return AssetUniqueId    == Other.AssetUniqueId
			&& ProviderUniqueId == Other.ProviderUniqueId;
	}

	bool operator!=(const FSkinningAssetBatchKey& Other) const
	{
		return !(*this == Other);
	}

	friend uint32 GetTypeHash(const FSkinningAssetBatchKey& Key)
	{
		return HashCombine(Key.AssetUniqueId, Key.ProviderUniqueId);
	}

private:
#if ENABLE_SKINNING_DEBUG_NAME
	FName DebugName;
#endif
	uint32 AssetUniqueId    = 0;
	uint32 ProviderUniqueId = 0;
};

/**
 * Render-thread interface to the skinning scene extension. Exposed via
 * FSceneInterface::GetSkinningSceneExtension so engine and plugin code can
 * mutate batch state without depending on the renderer module.
 *
 * Implemented by FSkinningSceneExtension in the renderer.
 */
class ISkinningSceneExtension
{
public:
	virtual ~ISkinningSceneExtension() = default;

	/** [RenderThread] Register a persistent UniqueAnimationCount override for the given batch key. */
	virtual void RegisterUniqueAnimationCountOverride(const FSkinningAssetBatchKey& Key, uint32 NewCount) = 0;

	/** [RenderThread] Unregisters the persistent UniqueAnimationCount override for the given batch key.*/
	virtual void UnregisterUniqueAnimationCountOverride(const FSkinningAssetBatchKey& Key) {}

	/** [RenderThread] Read the batch's latest UniqueAnimationCount applied since the last extension update. */
	virtual uint32 GetUniqueAnimationCount(const FSkinningAssetBatchKey& Key) const { return 0; }

	/** [RenderThread / Ray tracing gather] Ray tracing cache state for the primitive owning MeshObject. */
	virtual FSkinningRayTracingView GetRayTracingView(const FSkeletalMeshObject* MeshObject) const { return {}; }

	/** [RenderThread] The mesh object's current LOD as the skinning cache or a mesh deformer produces it, or an invalid geometry when neither does. */
	virtual FSkinnedGeometry GetSkinnedGeometry(FRDGBuilder& GraphBuilder, const FSkeletalMeshObject& MeshObject) { return {}; }

	/** [RenderThread] Makes the scene's bone transforms readable outside the graph for its remaining passes. */
	virtual void UseExternalBoneTransforms(FRDGBuilder& GraphBuilder) {}

	/** [RenderThread] The deformation inputs produced for the mesh object's latest updated LOD, OutClothPoses holding the cloth poses by section; false when none are produced for it. */
	virtual bool GetSceneDeformationInputs(const FSkeletalMeshObject& MeshObject, FGPUSkinSceneDeformationInputs& OutInputs, TArray<FGPUSkinSceneClothPose>& OutClothPoses) { return false; }

#if !UE_BUILD_SHIPPING
	/**
	 * [RenderThread] Reads back the pose of one instance after the next frame's skinning: the entry its draws read, or with bRayTracing the entry
	 * its ray tracing geometry is built from. OnReadback runs on the render thread once the GPU copy completes, a few frames later.
	 */
	virtual void RequestPoseReadback(const FSkeletalMeshObject* MeshObject, uint32 InstanceIndex, bool bRayTracing, TFunction<void(UE::SkinningCache::FPoseReadback&&)>&& OnReadback)
	{
		OnReadback({});
	}

	/** [RenderThread] Reads back the morph deltas of the mesh object's drawn (or with bRayTracing, ray traced) LOD after the next deformation input update; OnReadback runs on the render thread. */
	virtual void RequestDeformationInputReadback(const FSkeletalMeshObject* MeshObject, bool bRayTracing, TFunction<void(UE::DeformationInputs::FReadback&&)>&& OnReadback)
	{
		OnReadback({});
	}

	/**
	 * [RenderThread] Reads the mesh object's skinned geometry through the consumer shader API after the next frame's skinning, in the
	 * renderer that skins. OnReadback runs on the render thread.
	 */
	virtual void RequestSkinnedGeometryReadback(const FSkeletalMeshObject* MeshObject, TFunction<void(UE::SkinnedGeometry::FReadback&&)>&& OnReadback)
	{
		OnReadback({});
	}
#endif
};
