// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/Optional.h"

#define UE_API ENGINE_API

class FArchive;
class FSkeletalMeshLODRenderData;
class USkinnedAsset;
struct FSkeletalMeshLODSerializeParams;

/** Loads the render data of skeletal mesh LODs with inputs read from the asset that owns it. Saving and cooking are in SkeletalMeshRenderDataInputs.h. */
namespace UE::SkeletalMeshRenderData
{

/** Returns whether the buffers of all LODs stay in CPU memory, whatever their asset needs. This supports merging of skeletal meshes. */
bool ShouldForceKeepCPUResources();

/** Returns whether the buffers of a LOD stay in CPU memory after their render resources are initialized. */
bool NeedsCPUAccess(const USkinnedAsset& Owner, int32 LODIndex);

/** Returns what a LOD is loaded with. See Serialize in SkeletalMeshRenderDataInputs.h for bDerivedDataHasWireframe. */
FSkeletalMeshLODSerializeParams GetLODLoadParams(const USkinnedAsset& Owner, int32 LODIndex, bool bNeedsCPUAccess, TOptional<bool> bDerivedDataHasWireframe = {});

/** Loads the part of a LOD that might be streamed. */
UE_API void LoadStreamedLOD(FSkeletalMeshLODRenderData& LODRenderData, FArchive& Ar, USkinnedAsset& Owner, int32 LODIndex, bool bNeedsCPUAccess, TOptional<bool> bDerivedDataHasWireframe = {});

} // namespace UE::SkeletalMeshRenderData

#undef UE_API
