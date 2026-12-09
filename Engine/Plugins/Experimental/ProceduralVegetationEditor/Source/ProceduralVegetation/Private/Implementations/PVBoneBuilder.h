// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoneWeights.h"
#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#include "Facades/PVBoneFacade.h"

#include "UObject/ObjectMacros.h"

#include "PVBoneBuilder.generated.h"

struct FManagedArrayCollection;
struct FPVLODData;
class UPVMeshData;

/** Bone settings for one hierarchy. */
USTRUCT()
struct FPVBoneBuilderParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Bones", meta = (ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1",
		Tooltip = "How much bones are reduced. 0 keeps every bone, 1 keeps the fewest."))
	float ReductionStrength = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Bones", meta = (ClampMin = "0", UIMin = "0", Units = "Meters",
		Tooltip = "Longest arc, in metres, one bone may span. 0 removes the limit."))
	float MaxBoneArcLength = PV::Facades::DefaultMaxBoneArcLength;
};

/**
 * Builds a plant's bone hierarchy and skins its LOD meshes against it.
 *
 * Bones live in the Bones group of the original skeleton, and skin weights live on each LOD's mesh. Both are
 * per tier - see the R1 to R7 rules in PVBoneFacade.h.
 */
struct FPVBoneBuilder
{
	/**
	 * Builds an original skeleton from a refined LOD skeleton, keeping only its hard points. Foliage and bones are
	 * left out.
	 * @param InRefinedSkeleton The LOD skeleton to build from.
	 * @param OutOriginalSkeleton Receives the new skeleton, emptied first.
	 * @param OutRefinedToOriginalPoint Optional. One entry per refined point, holding its new index or INDEX_NONE
	 *        when the point was dropped. Asking for it also rejects duplicate bud numbers.
	 * @return False when the refined skeleton is missing attributes it needs, or has duplicate bud numbers and the
	 *         index map was asked for.
	 */
	static bool RecreateOriginalSkeleton(
		const FManagedArrayCollection& InRefinedSkeleton,
		FManagedArrayCollection& OutOriginalSkeleton,
		TArray<int32>* OutRefinedToOriginalPoint = nullptr
	);

	/**
	 * Replaces the Bones group of an original skeleton with a new hierarchy. Safe to call more than once.
	 * @param InOutOriginalSkeleton The skeleton to build from and write the bones into.
	 * @param InParams Bone settings for this hierarchy.
	 * @return False when no bones could be built, leaving any existing Bones group untouched.
	 */
	static bool CreateBones(FManagedArrayCollection& InOutOriginalSkeleton, const FPVBoneBuilderParams& InParams);

	/**
	 * Writes per-vertex skin weights onto every LOD mesh.
	 * @param InOriginalSkeleton The skeleton holding the bones to skin against.
	 * @param InOutLODs The LODs to skin.
	 * @return False when the skeleton has no bones, or any LOD could not be skinned.
	 */
	static bool SkinLODs(const FManagedArrayCollection& InOriginalSkeleton, TArrayView<FPVLODData> InOutLODs);

	/**
	 * Rebuilds the original skeleton from LOD 0, builds its bones and skins every LOD.
	 * @param InOutMeshData Mesh data whose collection is replaced by the new skeleton, and whose LODs are skinned.
	 * @param InParams Bone settings for this hierarchy.
	 * @return False when any step failed, in which case the mesh data may hold a skeleton but no bones.
	 */
	static bool BuildAndSkin(UPVMeshData& InOutMeshData, const FPVBoneBuilderParams& InParams);

	static TArray<UE::AnimationCore::FBoneWeights> SkinCollectionVertices(
		const FManagedArrayCollection& InSkeleton,
		TConstArrayView<PV::Facades::FBoneNode> InBones,
		float InBlendStiffness
	);
};
