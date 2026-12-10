// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderTracing.h"

#if UE_RENDER_TRACING_ENABLED

class FNaniteShadingPipelines;
class FPrimitiveSceneInfo;
class FRHIUniformBuffer;
class FScene;
class FStaticMeshBatch;
class IPrimitiveComponent;
class UMaterialInterface;
struct FNaniteShadingBin;
struct FNaniteShadingEntry;

namespace RenderTracing
{

enum class ENaniteShadingPipelineKind : uint8
{
	Triangle,
	Voxel,
	Curve
};

void PrimitivesAddedToScene(const FScene& Scene, TConstArrayView<FPrimitiveSceneInfo*> SceneInfos);

// Must be called before the scene extensions release the primitives' cached mesh draw commands and Nanite shading bins.
void PrimitivesRemovedFromScene(TConstArrayView<FPrimitiveSceneInfo*> SceneInfos);

// Must be called after the bin is registered, so that the reference count includes this registration.
void NaniteShadingBinRegistered(
	const FPrimitiveSceneInfo& SceneInfo,
	const FNaniteShadingPipelines& ShadingPipelines,
	const FNaniteShadingBin& ShadingBin,
	int32 MeshPass,
	int32 MaterialSectionIndex,
	ENaniteShadingPipelineKind PipelineKind);

// Must be called before the bin is unregistered, while the pipeline it refers to is still alive.
void NaniteShadingBinUnregistered(
	const FPrimitiveSceneInfo& SceneInfo,
	const FNaniteShadingPipelines& ShadingPipelines,
	const FNaniteShadingBin& ShadingBin,
	int32 MeshPass);

// Also emits one event for each distinct material render proxy used by the primitive's static meshes.
void MeshDrawCommandsCached(const FScene& Scene, const FPrimitiveSceneInfo& SceneInfo, TConstArrayView<FStaticMeshBatch> Meshes, int32 NumCommands);
void MeshDrawCommandsRemoved(const FPrimitiveSceneInfo& SceneInfo, int32 NumCommands);

// Called on the game thread by UpdateStaticMeshesForMaterials() for each component whose cached mesh draw commands and Nanite shading bins will
// be rebuilt in place by the next scene update. Also emits one event for each of the component's used materials.
void MaterialUpdateStaticMeshComponentSelected(uint64 UpdateID, const IPrimitiveComponent& Component, TConstArrayView<UMaterialInterface*> UsedMaterials);

// Called on the rendering thread once the selected primitives have been marked for a static mesh update. Their cached mesh draw commands and
// Nanite shading bins are removed and rebuilt by the next scene update.
void MaterialUpdateStaticMeshesQueued(uint64 UpdateID, int32 NumPrimitives);

// The editor's stale Nanite material bin scan (r.Nanite.MaterialBins.RefreshStaleMaterialUB). Starts a scan and returns its ID, or 0 if the
// MaterialCache channel is disabled, in which case the other scan events are skipped.
uint64 NaniteStaleBinScan(uint32 ReleasedSerialNumber);

// A shading bin whose pipeline references a uniform buffer other than its material proxy's current one.
void NaniteStaleShadingBin(uint64 ScanID, int32 MeshPass, int32 BinId, const FNaniteShadingEntry& ShadingEntry, const FRHIUniformBuffer* CurrentUniformBuffer);

// A primitive marked for a Nanite material bin rebuild because it holds a stale bin. The bin is the one which caused the mark; the rebuild
// replaces all of the primitive's bins in the same scene update.
void NaniteStaleBinPrimitiveMarked(uint64 ScanID, const FPrimitiveSceneInfo& SceneInfo, int32 MeshPass, int32 BinId);

}

#endif
