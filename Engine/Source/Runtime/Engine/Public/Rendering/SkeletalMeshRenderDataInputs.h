// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#define UE_API ENGINE_API

class FArchive;
class FSkeletalMeshLODRenderData;
class FSkeletalMeshRenderData;
class USkinnedAsset;
struct FSkeletalMeshLODSerializeParams;
struct FSkelMeshRenderSectionSerializeParams;

/** Serializes skeletal mesh render data and inits its resources, with inputs read from the settings of the asset that owns it. */
namespace UE::SkeletalMeshRenderData
{

/**
 * Serialize to/from the specified archive.
 *
 * When calling in a DDC context using USkinnedAsset::BuildDerivedDataKey, a call to this function should be wrapped with
 * FSkeletalMeshBuildVersionDDCSerializationScope, or the DDC key augmented/bumped, since otherwise the data format won't be correct.
 */
UE_API void Serialize(FSkeletalMeshRenderData& RenderData, FArchive& Ar, USkinnedAsset& Owner);

/** Serializes the part of a LOD that might be streamed. */
UE_API void SerializeStreamedLOD(FSkeletalMeshLODRenderData& LODRenderData, FArchive& Ar, USkinnedAsset& Owner, int32 LODIndex, bool bNeedsCPUAccess);

/** Returns what sections are serialized with, for an asset that saves them without their LOD. */
UE_API FSkelMeshRenderSectionSerializeParams GetSectionSerializeParams(const FArchive& Ar);

/** Returns what a LOD is serialized with. */
FSkeletalMeshLODSerializeParams GetLODSerializeParams(const FArchive& Ar, const USkinnedAsset& Owner, int32 LODIndex, bool bNeedsCPUAccess);

/** Returns whether the buffers of a LOD stay in CPU memory after their render resources are initialized. */
bool NeedsCPUAccess(const USkinnedAsset& Owner, int32 LODIndex);

/** Returns whether the buffers of all LODs stay in CPU memory, whatever their asset needs. This supports merging of skeletal meshes. */
bool ShouldForceKeepCPUResources();

/** Initializes the rendering resources, unless they already are. */
UE_API void InitResources(FSkeletalMeshRenderData& RenderData, bool bNeedsVertexColors, const USkinnedAsset& Owner);

/** Releases the rendering resources, if they are initialized. */
UE_API void ReleaseResources(FSkeletalMeshRenderData& RenderData);

#if WITH_EDITOR
/** Populates the LOD's inline morph target metadata from the owner's imported model, in the order of the owner's morph target names. */
UE_API void SyncMorphTargetMetadata(FSkeletalMeshLODRenderData& LODRenderData, const USkinnedAsset& Owner, int32 LODIndex);
#endif

} // namespace UE::SkeletalMeshRenderData

#undef UE_API
