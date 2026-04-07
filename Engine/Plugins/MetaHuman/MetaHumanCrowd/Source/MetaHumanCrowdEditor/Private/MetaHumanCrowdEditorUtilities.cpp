// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdEditorUtilities.h"

#include "Animation/Skeleton.h"
#include "BoneWeights.h"
#include "MaterialShared.h"
#include "MeshBoneReduction.h"
#include "MeshDescription.h"
#include "Modules/ModuleManager.h"
#include "NaniteSceneProxy.h"
#include "ReferenceSkeleton.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshOperations.h"
#include "SkeletalMeshTypes.h"

namespace UE::MetaHuman::CrowdEditorUtilities
{

void SafeEnableNanite(TNotNull<USkeletalMesh*> Mesh)
{
	UMaterialInterface* UnsupportedMaterialReplacement = nullptr;

	if (Mesh->NaniteSettings.bEnabled)
	{
		return;
	}

	FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

	for (FSkeletalMaterial& SkelMaterial : Mesh->GetMaterials())
	{
		if (!SkelMaterial.MaterialInterface)
		{
			continue;
		}

		if (!Nanite::IsSupportedBlendMode(*SkelMaterial.MaterialInterface))
		{
			if (!UnsupportedMaterialReplacement)
			{
				UnsupportedMaterialReplacement = LoadObject<UMaterialInterface>(nullptr, TEXTVIEW("/" UE_PLUGIN_NAME "/M_MaskedTransparent.M_MaskedTransparent"));
			}

			// If UnsupportedMaterialReplacement can't be loaded, this will be set to nullptr and 
			// should use the engine default material.
			SkelMaterial.MaterialInterface = UnsupportedMaterialReplacement;
		}

		if (SkelMaterial.MaterialInterface)
		{
			FMaterialUpdateContext UpdateContext;
			// Ensure the material has the usage flags required for Nanite skeletal mesh rendering.
			// Without these, NaniteResources.cpp will replace the material with the engine default at runtime.
			SkelMaterial.MaterialInterface->SetMaterialUsage(MATUSAGE_SkeletalMesh);
			SkelMaterial.MaterialInterface->SetMaterialUsage(MATUSAGE_Nanite);
		}
	}

	Mesh->NaniteSettings.bEnabled = true;
}

void RemoveUnusedBones(TNotNull<USkeletalMesh*> Mesh)
{
	FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

	IMeshBoneReductionModule& MeshBoneReductionModule = FModuleManager::Get().LoadModuleChecked<IMeshBoneReductionModule>("MeshBoneReduction");
	IMeshBoneReduction& MeshBoneReduction = *MeshBoneReductionModule.GetMeshBoneReductionInterface();
	
	const TArray<FName> ForceKeepBones;
	TArray<FName> BonesToRemove;
	MeshBoneReduction.BuildBonesToBeRemovedUsedBySkinWeights(Mesh, ForceKeepBones, BonesToRemove);

	MeshBoneReduction.ReduceBoneCounts(Mesh, ForceKeepBones, BonesToRemove, /* LODIndex */ 0, /* bIncludeBelowLODs */ true);
}

void SetOptimizeForInstancing(TNotNull<USkeletalMesh*> Mesh)
{
	for (int32 LODIndex = 0; LODIndex < Mesh->GetLODNum(); LODIndex++)
	{
		FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(LODIndex);
		LODInfo->BuildSettings.bOptimizeForInstancing = true;
	}
}

void RebindToSkeleton(TNotNull<USkeletalMesh*> Mesh, TNotNull<USkeleton*> NewSkeleton)
{
	const FReferenceSkeleton& MeshRefSkel = Mesh->GetRefSkeleton();
	const FReferenceSkeleton& TargetRefSkel = NewSkeleton->GetReferenceSkeleton();

	// Build the list of bone names to remove: bones present in the mesh but absent from the target skeleton.
	TArray<FName> BoneNamesToRemove;
	for (int32 BoneIndex = 0; BoneIndex < MeshRefSkel.GetRawBoneNum(); ++BoneIndex)
	{
		const FName BoneName = MeshRefSkel.GetBoneName(BoneIndex);
		if (TargetRefSkel.FindRawBoneIndex(BoneName) == INDEX_NONE)
		{
			BoneNamesToRemove.Add(BoneName);
		}
	}

	// Clean MeshDescriptions: redistribute skin weights away from removed bones, then delete the
	// bone elements entirely. We capture the surviving bone set from LOD 0 after cleanup so that
	// the RefSkeleton we build matches the compacted MeshDescription bone indices exactly.
	struct FSurvivingBone
	{
		FName Name;
		int32 ParentIndex = INDEX_NONE;
	};
	TArray<FSurvivingBone> SurvivingBones;

	const int32 NumLODs = Mesh->GetLODNum();
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		const FMeshDescription* ExistingDesc = Mesh->GetMeshDescription(LODIndex);
		if (!ExistingDesc)
		{
			continue;
		}

		FMeshDescription MeshDesc = *ExistingDesc;

		if (BoneNamesToRemove.Num() > 0)
		{
			UE::AnimationCore::FBoneWeightsSettings BoneWeightSettings;
			FSkeletalMeshOperations::RemoveBones(MeshDesc, BoneNamesToRemove, BoneWeightSettings);
		}

		FSkeletalMeshOperations::RemoveUnusedBones(MeshDesc);

		// Capture the surviving bone set from the cleaned LOD 0 MeshDescription. After
		// RemoveUnusedBones, bone element IDs are compacted and contiguous, and parent indices
		// are already remapped to the compacted space. We use this to build a RefSkeleton whose
		// indices are guaranteed to match the MeshDescription bone indices.
		if (LODIndex == 0)
		{
			FSkeletalMeshConstAttributes Attrs(MeshDesc);
			check(Attrs.HasBones());

			FSkeletalMeshAttributesShared::FBoneNameAttributesConstRef BoneNameAttr = Attrs.GetBoneNames();
			FSkeletalMeshAttributes::FBoneParentIndexAttributesConstRef BoneParentAttr = Attrs.GetBoneParentIndices();

			for (const FBoneID BoneID : Attrs.Bones().GetElementIDs())
			{
				FSurvivingBone& Bone = SurvivingBones.AddDefaulted_GetRef();
				Bone.Name = BoneNameAttr.Get(BoneID);
				Bone.ParentIndex = BoneParentAttr.Get(BoneID);
			}
		}

		Mesh->CreateMeshDescription(LODIndex, MoveTemp(MeshDesc));
		Mesh->CommitMeshDescription(LODIndex);
	}

	// LOD 0 should always have a valid Mesh Description and therefore SurvivingBones should be 
	// populated correctly.
	ensure(!SurvivingBones.IsEmpty());

	// Rebuild the RefSkeleton from the bones that survived in the cleaned LOD 0 MeshDescription,
	// preserving the mesh's own rest poses. The bone set and ordering comes from the compacted
	// MeshDescription (which RemoveUnusedBones pruned to only skin-weighted bones and their
	// ancestors), ensuring the RefSkeleton indices match the MeshDescription bone indices.
	FReferenceSkeleton NewRefSkel;
	{
		FReferenceSkeletonModifier Modifier(NewRefSkel, NewSkeleton);
		for (const FSurvivingBone& Bone : SurvivingBones)
		{
			const int32 OrigIdx = MeshRefSkel.FindRawBoneIndex(Bone.Name);
			check(OrigIdx != INDEX_NONE);

			FMeshBoneInfo BoneInfo;
			BoneInfo.Name = Bone.Name;
			BoneInfo.ParentIndex = Bone.ParentIndex;

			const FTransform& BonePose = MeshRefSkel.GetRawRefBonePose()[OrigIdx];
			Modifier.Add(BoneInfo, BonePose);
		}
	}

	// Apply the new skeleton, cleaned ref skeleton, and trigger a full rebuild.
	{
		FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

		Mesh->SetSkeleton(NewSkeleton);
		Mesh->SetRefSkeleton(NewRefSkel);
		Mesh->CalculateInvRefMatrices();
	}
}

} // namespace UE::MetaHuman::CrowdEditorUtilities
