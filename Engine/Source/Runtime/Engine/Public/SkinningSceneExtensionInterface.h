// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#ifndef ENABLE_SKINNING_DEBUG_NAME
#define ENABLE_SKINNING_DEBUG_NAME (UE_BUILD_DEBUG | UE_BUILD_DEVELOPMENT)
#endif

class USkinnedAsset;
class UTransformProviderData;
class FSkeletalMeshObject;
class FRayTracingGeometry;
class FRHIUniformBuffer;
class FRDGPooledBuffer;

/**
 * Returns whether the skinning ray tracing cache is enabled (r.Skinning.Cache.RayTracing), instanced skeletal meshes are
 * ray traced (r.RayTracing.Geometry.InstancedSkeletalMeshes) and ray tracing is allowed.
 * Individual meshes may still be ineligible, e.g. without a unified bone map or when rendering static.
 */
ENGINE_API bool IsSkinningRayTracingCacheEnabled();

/**
 * Ray tracing geometry skinned for one transform slot (animation index) of an instanced skinned mesh.
 */
struct FSkinningRayTracingSlot
{
	const FRayTracingGeometry* Geometry = nullptr;
};

/** Ray tracing cache state of a primitive. Views renderer-owned data; valid until the next scene update. */
struct FSkinningRayTracingView
{
	/** Indexed by slot. Instances of slots without geometry must fall back to static geometry. */
	TConstArrayView<FSkinningRayTracingSlot> Slots;

	/**
	 * Primitive instance indices sorted by slot. Instances of slot S are InstanceIndices[SlotOffsets[S], SlotOffsets[S + 1]);
	 * instances of slots out of range are the tail starting at SlotOffsets[Slots.Num()] and always use the static fallback.
	 */
	TConstArrayView<uint32> InstanceIndices;
	TConstArrayView<uint32> SlotOffsets;

	/** Instances of slots without geometry and of slots out of range, which use the static fallback. */
	TConstArrayView<uint32> FallbackInstanceIndices;

	/** Buffers holding the skinned vertices (positions and tangents) read by hit shaders; each must be registered with the ray tracing instance collector. */
	TConstArrayView<FRDGPooledBuffer*> VertexBuffers;

	/** Local vertex factory uniform buffer override shared by all slots; binds tangents from the hit group vertex buffer. */
	FRHIUniformBuffer* VertexFactoryUniformBuffer = nullptr;

	int32 LODIndex = INDEX_NONE;

	bool IsValid() const
	{
		return LODIndex != INDEX_NONE;
	}
};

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
};
