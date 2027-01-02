// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The part of the direct build of a skeletal mesh that works with other assets: it gathers what the build takes from animations, LOD
// settings assets and clothing, and applies the results to the mesh. The build itself is in SkeletalMeshBuilder.cpp.

#include "SkeletalMeshBuilder.h"

#if WITH_ENGINE // the skeletal mesh render data is in Engine

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceHelpers.h"
#include "Animation/AttributesRuntime.h"
#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "BonePose.h"
#include "ClothingAsset.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "Engine/SkinnedAssetCommon.h"
#include "LODUtilities.h"
#include "MeshBoneReduction.h"
#include "Misc/MemStack.h"
#include "Modules/ModuleManager.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshBuildData.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLODsBuild.h"
#include "SkeletalMeshReductionSettings.h"
#include "SkinnedMeshComponentScopes.h"

namespace UE::SkeletalMeshBuilder
{

// Returns the matrix of every bone of the ref skeleton that puts a mesh in the bake pose of a LOD, relative to the reference pose.
// They are matrices and not transforms, as a non-uniformly scaled bone shears the bones below it.
// Only the bones that the LOD removes are posed, since the pose of a bone that stays is applied again by skinning.
// Returns nothing if the LOD has no bake pose or removes no bones.
static TArray<FMatrix> ComputeBakePoseTransforms(USkeletalMesh& SkeletalMesh, const int32 LODIndex)
{
	TArray<FMatrix> RelativeToRefPoseTransforms;

	const UAnimSequence* BakePoseAnim = SkeletalMesh.GetBakePose(LODIndex);
	if (!BakePoseAnim)
	{
		return RelativeToRefPoseTransforms;
	}

	TMap<FBoneIndexType, FBoneIndexType> BonesToRemove;
	IMeshBoneReduction* MeshBoneReduction = FModuleManager::Get().LoadModuleChecked<IMeshBoneReductionModule>("MeshBoneReduction").GetMeshBoneReductionInterface();
	if (!MeshBoneReduction || !MeshBoneReduction->GetBoneReductionData(&SkeletalMesh, LODIndex, BonesToRemove))
	{
		return RelativeToRefPoseTransforms;
	}

	FMemMark Mark(FMemStack::Get());

	const FReferenceSkeleton& RefSkeleton = SkeletalMesh.GetRefSkeleton();
	const int32 NumBones = RefSkeleton.GetNum();

	// The component space retarget base pose, which is the same as the ref pose unless it was edited.
	TArray<FTransform> ComponentSpaceRefPose;
	FAnimationRuntime::FillUpComponentSpaceTransforms(RefSkeleton, RefSkeleton.GetRefBonePose(), ComponentSpaceRefPose);

	TArray<FBoneIndexType> RequiredBoneIndices;
	RequiredBoneIndices.SetNumUninitialized(NumBones);
	for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
	{
		RequiredBoneIndices[BoneIndex] = static_cast<FBoneIndexType>(BoneIndex);
	}

	FBoneContainer RequiredBones(RequiredBoneIndices, UE::Anim::ECurveFilterMode::DisallowAll, SkeletalMesh);
	RequiredBones.SetUseRAWData(true);

	FCompactPose Pose;
	Pose.SetBoneContainer(&RequiredBones);
	Pose.ResetToRefPose();

	FBlendedCurve Curve;
	Curve.InitFrom(RequiredBones);
	UE::Anim::FStackAttributeContainer Attributes;
	FAnimationPoseData AnimationPoseData(Pose, Curve, Attributes);

	const USkeleton* Skeleton = SkeletalMesh.GetPartial<FSkeletalMeshEngineData>().GetSkeleton();
	const FName RetargetSource = Skeleton->GetRetargetSourceForMesh(&SkeletalMesh);
	UE::Anim::BuildPoseFromModel(BakePoseAnim->GetDataModel(), AnimationPoseData, 0.0, EAnimInterpolationType::Step, RetargetSource, Skeleton->GetRefLocalPoses(RetargetSource));

	TArray<FMatrix> ComponentSpaceBakePose;
	ComponentSpaceBakePose.SetNumUninitialized(NumBones);
	RelativeToRefPoseTransforms.SetNumUninitialized(NumBones);
	for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
	{
		const FMatrix ComponentSpaceRefMatrix = ComponentSpaceRefPose[BoneIndex].ToMatrixWithScale();
		if (BonesToRemove.Contains(static_cast<FBoneIndexType>(BoneIndex)))
		{
			ComponentSpaceBakePose[BoneIndex] = Pose[FCompactPoseBoneIndex(BoneIndex)].ToMatrixWithScale();

			const int32 ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);
			if (ParentIndex != INDEX_NONE)
			{
				ComponentSpaceBakePose[BoneIndex] *= ComponentSpaceBakePose[ParentIndex];
			}
		}
		else
		{
			ComponentSpaceBakePose[BoneIndex] = ComponentSpaceRefMatrix;
		}

		RelativeToRefPoseTransforms[BoneIndex] = ComponentSpaceRefMatrix.Inverse() * ComponentSpaceBakePose[BoneIndex];
	}

	return RelativeToRefPoseTransforms;
}

// The settings of a LOD settings asset replace those of the mesh, for as many LODs as the asset has.
static TArray<FSkeletalMeshOptimizationSettings> GetReductionSettings(const USkeletalMesh& SkeletalMesh, const int32 NumLODs)
{
	TArray<FSkeletalMeshOptimizationSettings> ReductionSettings;
	ReductionSettings.SetNum(NumLODs);

	const USkeletalMeshLODSettings* LODSettings = SkeletalMesh.GetLODSettings();
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		if (LODSettings && LODIndex < LODSettings->GetNumberOfSettings())
		{
			ReductionSettings[LODIndex] = LODSettings->GetSettingsForLODLevel(LODIndex).GetReductionSettings();
		}
		else if (const FSkeletalMeshLODInfo* LODInfo = SkeletalMesh.GetLODInfo(LODIndex))
		{
			ReductionSettings[LODIndex] = LODInfo->ReductionSettings;
		}
	}
	return ReductionSettings;
}

static void ApplyResult(USkeletalMesh& SkeletalMesh, const int32 LODIndex, FLODBuildResult&& Result)
{
	if (Result.ReductionCacheData)
	{
		TArray<FInlineReductionCacheData>& ReductionCacheDatas = SkeletalMesh.GetImportedModel()->InlineReductionCacheDatas;
		if (!ReductionCacheDatas.IsValidIndex(LODIndex))
		{
			ReductionCacheDatas.SetNum(LODIndex + 1);
		}
		ReductionCacheDatas[LODIndex] = *Result.ReductionCacheData;
	}

	if (!Result.bLODModelIsBuilt)
	{
		return;
	}

	FSkeletalMeshLODInfo* LODInfo = SkeletalMesh.GetLODInfo(LODIndex);
	check(LODInfo);
	LODInfo->bHasBeenSimplified = Result.bIsSimplified;
	if (Result.bIsSimplified)
	{
		LODInfo->LODMaterialMap = MoveTemp(Result.LODMaterialMap);

#if WITH_EDITORONLY_DATA
		// LOD 0 is never generated from another LOD, so it was reduced from what was imported
		if (LODIndex == 0)
		{
			if (const UAssetImportData* AssetImportData = SkeletalMesh.GetPartial<FSkeletalMeshEngineData>().GetAssetImportData())
			{
				LODInfo->SourceImportFilename = AssetImportData->GetFirstFilename();
			}
		}
#endif
	}
}

} // namespace UE::SkeletalMeshBuilder

bool FSkeletalMeshBuilder::BuildLODs(FSkeletalMeshRenderData& OutRenderData, USkeletalMesh* SkeletalMesh, const ITargetPlatform* TargetPlatform)
{
	using namespace UE::SkeletalMeshBuilder;

	TRACE_CPUPROFILER_EVENT_SCOPE(FSkeletalMeshBuilder::BuildLODs);

	check(SkeletalMesh);
	check(TargetPlatform);

	FSkeletalMeshModel* SkeletalMeshModel = SkeletalMesh->GetImportedModel();
	check(SkeletalMeshModel);
	const int32 NumLODs = SkeletalMeshModel->LODModels.Num();

	FLODsBuild LODsBuild(*SkeletalMesh, *TargetPlatform, GetReductionSettings(*SkeletalMesh, NumLODs));
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		if (LODsBuild.IsLODBuilt(LODIndex))
		{
			LODsBuild.SetBakePose(LODIndex, ComputeBakePoseTransforms(*SkeletalMesh, LODIndex));
		}
	}

	// Depends on the clothing, so this has to come before it is unbound
	const bool bNaniteFallbackPotentiallyReduced = SkeletalMesh->GetPartial<FSkeletalMeshBuildData>().IsNaniteFallbackPotentiallyReduced();

	if (SkeletalMesh->IsNaniteAssembly())
	{
		// The assembly data needs the composed ref pose
		SkeletalMesh->CalculateInvRefMatrices();
	}

	// Prevent any PostEdit change during the build
	FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh, false, false);

	// Clothing is bound to the sections that are about to be replaced
	TArray<TArray<ClothingAssetUtils::FClothingAssetMeshBinding>> ClothingBindings;
	ClothingBindings.SetNum(NumLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		if (LODsBuild.IsLODBuilt(LODIndex))
		{
			constexpr bool bBackupUnmappedBindings = true;
			FLODUtilities::UnbindClothingAndBackup(SkeletalMesh, ClothingBindings[LODIndex], LODIndex, bBackupUnmappedBindings);
		}
	}

	TArray<FLODBuildResult> Results;
	const bool bSucceeded = LODsBuild.Build(OutRenderData, bNaniteFallbackPotentiallyReduced, Results);

	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		if (LODsBuild.IsLODBuilt(LODIndex))
		{
			ApplyResult(*SkeletalMesh, LODIndex, MoveTemp(Results[LODIndex]));

			// Re-apply the clothing using the UserSectionsData, this will ensure we remap correctly the cloth if the reduction has change the number of sections
			FLODUtilities::RestoreClothingFromBackup(SkeletalMesh, ClothingBindings[LODIndex], LODIndex);
			SkeletalMeshModel->LODModels[LODIndex].SyncronizeUserSectionsDataArray();
		}
	}

	return bSucceeded;
}

#endif // WITH_ENGINE
