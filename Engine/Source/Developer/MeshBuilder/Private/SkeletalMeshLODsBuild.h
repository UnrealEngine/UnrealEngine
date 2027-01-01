// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_ENGINE // the skeletal mesh render data is in Engine

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Matrix.h"
#include "Misc/Optional.h"
#include "Rendering/SkeletalMeshReductionSourceData.h"

class FSkeletalMeshRenderData;
class IMeshReduction;
class ITargetPlatform;
class USkeletalMesh;
struct FSkeletalMeshOptimizationSettings;

namespace UE::SkeletalMeshBuilder
{

struct FLODBuildState;

/** What the build of a LOD changes on the mesh besides its LOD model. The caller of the build applies it. */
struct FLODBuildResult
{
	/** The size of the LOD before its own reduction. Not set for a LOD that is generated from another one. */
	TOptional<FInlineReductionCacheData> ReductionCacheData;

	/** Whether the LOD model was built. Nothing below is set if it wasn't. */
	bool bLODModelIsBuilt = false;

	/** Whether the LOD model comes from a reduction, of another LOD or of the mesh description of the LOD itself. */
	bool bIsSimplified = false;

	/** The material map of a simplified LOD. The sections of a LOD can change with every reduction, and the map follows them. */
	TArray<int32> LODMaterialMap;
};

/**
 * Builds all the LODs of a skeletal mesh from their mesh descriptions, in two steps. Creating it decides which LODs are built. Before
 * Build, the caller unbinds the clothing of those LODs and passes in their bake poses.
 */
class FLODsBuild
{
public:
	/** Takes the reduction settings that apply to each LOD, which can be those of a LOD settings asset. */
	FLODsBuild(USkeletalMesh& InSkeletalMesh, const ITargetPlatform& InTargetPlatform, TConstArrayView<FSkeletalMeshOptimizationSettings> ReductionSettings);
	~FLODsBuild();

	FLODsBuild(const FLODsBuild&) = delete;
	FLODsBuild& operator=(const FLODsBuild&) = delete;

	/** Returns false for a LOD that has nothing to be built from. Its LOD model is left as it is. */
	bool IsLODBuilt(int32 LODIndex) const;

	/** Sets the bake pose of a LOD as one matrix per bone of the ref skeleton, relative to the reference pose. */
	void SetBakePose(int32 LODIndex, TArray<FMatrix>&& BakePoseTransforms);

	/**
	 * Builds the LOD models in the mesh and the Nanite data in the render data. The results have an entry for every LOD, and have to be
	 * applied also when the build fails.
	 */
	bool Build(FSkeletalMeshRenderData& OutRenderData, bool bNaniteFallbackPotentiallyReduced, TArray<FLODBuildResult>& OutResults);

private:
	void GatherPreviousSections();
	void GetResult(int32 LODIndex, TConstArrayView<FLODBuildResult> PreviousResults, FLODBuildResult& OutResult) const;

	USkeletalMesh& SkeletalMesh;
	const ITargetPlatform& TargetPlatform;
	const IMeshReduction* MeshReduction;
	TArray<FLODBuildState> States;
};

} // namespace UE::SkeletalMeshBuilder

#endif // WITH_ENGINE
