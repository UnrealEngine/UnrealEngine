// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdEditorUtilities.h"

#include "MetaHumanCrowdEditorLog.h"

#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "AnimationBlueprintLibrary.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "PreviewScene.h"
#include "BoneWeights.h"
#include "Logging/StructuredLog.h"
#include "MaterialShared.h"
#include "MeshBoneReduction.h"
#include "MeshDescription.h"
#include "Modules/ModuleManager.h"
#include "NaniteSceneProxy.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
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

bool TryRebindToSkeleton(TNotNull<USkeletalMesh*> Mesh, TNotNull<USkeleton*> NewSkeleton)
{
	const FReferenceSkeleton& MeshRefSkel = Mesh->GetRefSkeleton();
	const FReferenceSkeleton& TargetRefSkel = NewSkeleton->GetReferenceSkeleton();

	// Validate that the target skeleton shares at least one bone with the mesh.
	bool bHasCommonBone = false;
	for (int32 BoneIndex = 0; BoneIndex < MeshRefSkel.GetRawBoneNum(); ++BoneIndex)
	{
		if (TargetRefSkel.FindRawBoneIndex(MeshRefSkel.GetBoneName(BoneIndex)) != INDEX_NONE)
		{
			bHasCommonBone = true;
			break;
		}
	}

	if (!bHasCommonBone)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "TryRebindToSkeleton: Skeleton '{Skeleton}' has no bones in common with mesh '{Mesh}'",
			("Skeleton", *NewSkeleton->GetPathName()), ("Mesh", *Mesh->GetPathName()));
		return false;
	}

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

	// If MeshDescriptions are not present, reconstruct them from the ImportedModel
	// so that the bone cleanup below has data to work with.
	FSkeletalMeshModel* ImportedModel = Mesh->GetImportedModel();
	if (ImportedModel)
	{
		const int32 NumImportedLODs = ImportedModel->LODModels.Num();

		if (NumImportedLODs > 0 && ImportedModel->LODModels[0].NumVertices == 0)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "TryRebindToSkeleton: LOD 0 of mesh '{Mesh}' has no vertices",
				("Mesh", *Mesh->GetPathName()));
			return false;
		}

		if (Mesh->GetNumSourceModels() < NumImportedLODs)
		{
			Mesh->SetNumSourceModels(NumImportedLODs);
		}

		for (int32 LODIndex = 0; LODIndex < NumImportedLODs; ++LODIndex)
		{
			if (!Mesh->HasMeshDescription(LODIndex))
			{
				FMeshDescription MeshDescription;
				ImportedModel->LODModels[LODIndex].GetMeshDescription(Mesh, LODIndex, MeshDescription);
				Mesh->CreateMeshDescription(LODIndex, MoveTemp(MeshDescription));
				Mesh->CommitMeshDescription(LODIndex);
			}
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

	return true;
}

UAnimSequence* BakeAnimation(
	TNotNull<UAnimSequence*> SourceAnim,
	TNotNull<USkeletalMesh*> TargetMesh,
	const FString& AnimAssetName,
	UObject* Outer)
{
	const int32 NumFrames = SourceAnim->GetNumberOfSampledKeys();

	if (NumFrames <= 0)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "BakeAnimation: source animation '{AnimName}' has no sampled keys.", SourceAnim->GetName());
		return nullptr;
	}

	const FFrameRate FrameRate = SourceAnim->GetSamplingFrameRate();

	if (!FrameRate.IsValid() || FrameRate.AsDecimal() <= 0.0)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "BakeAnimation: source animation '{AnimName}' has an invalid frame rate.", SourceAnim->GetName());
		return nullptr;
	}

	// Create a FPreviewScene to host the component.The component is not world-ticked,
	// instead we drive it manually per frame.
	FPreviewScene PreviewScene;

	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetSkeletalMesh(TargetMesh);
	Component->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	Component->SetAnimation(SourceAnim);

	// Disable URO, as per MovieSceneToolHelpers.cpp
	Component->bEnableUpdateRateOptimizations = false;
	Component->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

	PreviewScene.AddComponent(Component, FTransform::Identity);
	Component->InitAnim(true);

	// Propagates the curve filter to the PostProcess ABP instance too
	Component->RecalcRequiredCurves();

	// Inject float curves from the source animation into the pose context each frame via
	// SetPreviewCurveOverride. When driving evaluation manually (SetPosition -> TickAnimation ->
	// RefreshBoneTransforms), float curves from the source animation are not automatically
	// decompressed and fed into the pose context -- that happens as part of the full animation
	// graph evaluation which is not active in this path. SetPreviewCurveOverride writes values
	// directly into the PreviewCurveOverride map; PropagatePreviewCurve then combines them into
	// the pose context after each evaluation, making them available to the post-process ABP.
	TArray<FName> FloatCurveNames;
	UAnimationBlueprintLibrary::GetAnimationCurveNames(SourceAnim, ERawCurveTrackTypes::RCT_Float, FloatCurveNames);
	UAnimSingleNodeInstance* SingleNodeInstance = Component->GetSingleNodeInstance();

	const FReferenceSkeleton& RefSkeleton = TargetMesh->GetRefSkeleton();
	const int32 NumMeshBones = RefSkeleton.GetNum();

	USkeleton* MeshSkeleton = TargetMesh->GetSkeleton();

	// Build mesh-to-skeleton bone index map. Mesh bone indices don't map 1:1 to skeleton bone indices
	TArray<int32> MeshToSkeletonBoneIndexMap;
	TSet<FName> SkeletonBoneNames;

	// Map each mesh bone to its skeleton bone index. When multiple mesh bones share the same
	// skeleton bone, only the first one is recorded to avoid writing duplicate keys per frame.
	TSet<int32> SeenSkeletonBoneIndices;
	for (int32 MeshBoneIdx = 0; MeshBoneIdx < NumMeshBones; MeshBoneIdx++)
	{
		const int32 SkeletonBoneIdx = MeshSkeleton->GetSkeletonBoneIndexFromMeshBoneIndex(TargetMesh, MeshBoneIdx);

		if (SkeletonBoneIdx != INDEX_NONE && !SeenSkeletonBoneIndices.Contains(SkeletonBoneIdx))
		{
			SeenSkeletonBoneIndices.Add(SkeletonBoneIdx);
			MeshToSkeletonBoneIndexMap.Add(SkeletonBoneIdx);
			const FName SkeletonBoneName = MeshSkeleton->GetReferenceSkeleton().GetBoneName(SkeletonBoneIdx);
			SkeletonBoneNames.Add(SkeletonBoneName);
		}
		else
		{
			MeshToSkeletonBoneIndexMap.Add(INDEX_NONE);
		}
	}

	TMap<FName, TArray<FVector>> PositionKeys;
	TMap<FName, TArray<FQuat>> RotationKeys;
	TMap<FName, TArray<FVector>> ScaleKeys;

	for (const FName& BoneName : SkeletonBoneNames)
	{
		PositionKeys.Add(BoneName).Reserve(NumFrames);
		RotationKeys.Add(BoneName).Reserve(NumFrames);
		ScaleKeys.Add(BoneName).Reserve(NumFrames);
	}

	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		const float Time = SourceAnim->GetTimeAtFrame(Frame);
		const float DeltaTime = 1.0f / FrameRate.AsDecimal();

		if (SingleNodeInstance)
		{
			for (const FName& CurveName : FloatCurveNames)
			{
				const float CurveValue = SourceAnim->EvaluateCurveData(CurveName, FAnimExtractContext(static_cast<double>(Time)));
				SingleNodeInstance->SetPreviewCurveOverride(CurveName, CurveValue, false);
			}
		}

		Component->SetPosition(Time, false);
		Component->TickAnimation(DeltaTime, false);
		Component->RefreshBoneTransforms();
		Component->RefreshFollowerComponents();
		Component->UpdateComponentToWorld();
		Component->FinalizeBoneTransform();

		// Read the final evaluated component-space transforms (includes PostProcess ABP output).
		// Map mesh bone indices to skeleton bone indices, compute local transform relative to parent in component space.
		const TArray<FTransform>& ComponentSpaceTransforms = Component->GetComponentSpaceTransforms();

		for (int32 MeshBoneIdx = 0; MeshBoneIdx < NumMeshBones && MeshBoneIdx < ComponentSpaceTransforms.Num(); MeshBoneIdx++)
		{
			const int32 SkeletonBoneIdx = MeshToSkeletonBoneIndexMap[MeshBoneIdx];

			if (SkeletonBoneIdx == INDEX_NONE)
			{
				continue;
			}

			const FName BoneName = MeshSkeleton->GetReferenceSkeleton().GetBoneName(SkeletonBoneIdx);
			const int32 MeshParentIdx = RefSkeleton.GetParentIndex(MeshBoneIdx);
			FTransform LocalTransform = ComponentSpaceTransforms[MeshBoneIdx];

			if (ComponentSpaceTransforms.IsValidIndex(MeshParentIdx))
			{
				LocalTransform = ComponentSpaceTransforms[MeshBoneIdx].GetRelativeTransform(ComponentSpaceTransforms[MeshParentIdx]);
			}

			PositionKeys[BoneName].Add(LocalTransform.GetTranslation());
			RotationKeys[BoneName].Add(LocalTransform.GetRotation());
			ScaleKeys[BoneName].Add(LocalTransform.GetScale3D());
		}
	}

	UAnimSequence* OutAnim = NewObject<UAnimSequence>(Outer, *AnimAssetName, RF_Public);
	OutAnim->SetSkeleton(TargetMesh->GetSkeleton());
	OutAnim->SetPreviewMesh(TargetMesh);
	// Set the retarget source to the target mesh so the runtime knows the bone transforms
	// were authored for this specific mesh's bone positions, not the skeleton ref pose.
	OutAnim->RetargetSource = NAME_None;
	OutAnim->SetRetargetSourceAsset(TargetMesh);

	IAnimationDataController& Controller = OutAnim->GetController();
	Controller.OpenBracket(NSLOCTEXT("MetaHumanCrowdEditorUtilities", "BakeAnim", "Bake Animation"));
	Controller.InitializeModel();
	Controller.SetFrameRate(FrameRate);
	Controller.SetNumberOfFrames(FFrameNumber(NumFrames - 1));

	for (const TPair<FName, TArray<FVector>>& It : PositionKeys)
	{
		const FName& BoneName = It.Key;
		Controller.AddBoneCurve(BoneName);
		Controller.SetBoneTrackKeys(
			BoneName,
			It.Value,
			RotationKeys[BoneName],
			ScaleKeys[BoneName]);
	}

	Controller.NotifyPopulated();
	Controller.CloseBracket();

	OutAnim->PostEditChange();
	OutAnim->MarkPackageDirty();

	return OutAnim;
}

UAnimSequence* MergeAnimations(
	UAnimSequence* FaceAnim,
	UAnimSequence* BodyAnim,
	TNotNull<USkeleton*> TargetSkeleton,
	const FString& AnimAssetName,
	UObject* Outer,
	FName FaceRootBoneName)
{
	// At least one input must be valid
	if (!FaceAnim && !BodyAnim)
	{
		return nullptr;
	}

	// TODO: We need better handling here. For now, report warnings
	if (FaceAnim && BodyAnim)
	{
		if (FaceAnim->GetSamplingFrameRate() != BodyAnim->GetSamplingFrameRate())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning,
				"MergeAnimations: frame rate mismatch between face ('{FaceAnimName}', {FaceAnimFps} fps) and body ('{BodyAnimName}', {BodyAnimFps} fps). "
				"Using face frame rate. Body tracks may be sampled at incorrect times.",
				FaceAnim->GetName(),
				FaceAnim->GetSamplingFrameRate().AsDecimal(),
				BodyAnim->GetName(),
				BodyAnim->GetSamplingFrameRate().AsDecimal());
		}
		if (FaceAnim->GetNumberOfSampledKeys() != BodyAnim->GetNumberOfSampledKeys())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning,
				"MergeAnimations: length mismatch between face ('{FaceAnimName}', {FaceAnimFrameNum} frames) and body ('{BodyAnimName}', {BodyAnimFrameNum} frames). "
				"Output length matches face. If body is shorter, its last frame is held; if body is longer, extra body frames are discarded.",
				FaceAnim->GetName(),
				FaceAnim->GetNumberOfSampledKeys(),
				BodyAnim->GetName(),
				BodyAnim->GetNumberOfSampledKeys());
		}
	}

	UAnimSequence* PrimaryAnim = FaceAnim ? FaceAnim : BodyAnim;
	const FFrameRate FrameRate = PrimaryAnim->GetSamplingFrameRate();
	const int32 NumFrames = PrimaryAnim->GetNumberOfSampledKeys();
	if (NumFrames <= 0)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: primary animation '{AnimName}' has no sampled keys.", PrimaryAnim->GetName());
		return nullptr;
	}

	TMap<FName, TArray<FVector>> PositionKeys;
	TMap<FName, TArray<FQuat>> RotationKeys;
	TMap<FName, TArray<FVector>> ScaleKeys;

	// Body tracks are written first. Face tracks (below) write second and overwrite the body
	// values for any shared bone. When FaceRootBoneName is set, the face track list is filtered
	// to just that bone and its descendants, limiting which shared bones get overwritten. When
	// FaceRootBoneName is NAME_None, ALL face tracks overwrite their body-track counterparts.
	if (BodyAnim)
	{
		IAnimationDataModel* BodyModel = BodyAnim->GetDataModelInterface().GetInterface();
		const int32 BodyNumFrames = BodyAnim->GetNumberOfSampledKeys();
		const USkeleton* BodySkeleton = BodyAnim->GetSkeleton();

		if (BodyNumFrames <= 0)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: BodyAnim '{BodyAnimName}' has no sampled keys - skipping body tracks.", BodyAnim->GetName());
		}
		else if (!BodyModel)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: BodyAnim '{BodyAnimName}' has no data model - skipping body tracks", BodyAnim->GetName());
		}
		else if (!BodySkeleton)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: BodyAnim '{BodyAnimName}' has no skeleton - skipping body tracks", BodyAnim->GetName());
		}
		else
		{
			TArray<FName> BodyTrackNames;
			BodyModel->GetBoneTrackNames(BodyTrackNames);

			// If the body animation has a RetargetSourceAsset, its stored bone track data is
			// encoded relative to that retarget source mesh's rest pose, not the skeleton's.
			// Use it as the source rest reference so our change-of-basis matches what the
			// runtime would do when evaluating the animation on the source skeleton.
			const USkeletalMesh* BodyRetargetSourceMesh = BodyAnim->GetRetargetSourceAsset().LoadSynchronous();
			const FReferenceSkeleton& SourceRefSkel = BodyRetargetSourceMesh
				? BodyRetargetSourceMesh->GetRefSkeleton()
				: BodySkeleton->GetReferenceSkeleton();
			const FReferenceSkeleton& TargetRefSkel = TargetSkeleton->GetReferenceSkeleton();

			for (const FName& BoneName : BodyTrackNames)
			{
				const int32 TargetBoneIdx = TargetRefSkel.FindBoneIndex(BoneName);
				const int32 SourceBoneIdx = SourceRefSkel.FindBoneIndex(BoneName);

				if (TargetBoneIdx == INDEX_NONE || SourceBoneIdx == INDEX_NONE)
				{
					continue;
				}

				TArray<FVector>& Positions = PositionKeys.Add(BoneName);
				TArray<FQuat>& Rotations = RotationKeys.Add(BoneName);
				TArray<FVector>& Scales = ScaleKeys.Add(BoneName);
				Positions.Reserve(NumFrames);
				Rotations.Reserve(NumFrames);
				Scales.Reserve(NumFrames);

				// Express the animated local transform as if it were authored on the target skeleton's rest pose.
				// final = target_rest * (source_rest^-1 * anim_local).
				const FTransform SourceRest = SourceRefSkel.GetRawRefBonePose()[SourceBoneIdx];
				const FTransform TargetRest = TargetRefSkel.GetRawRefBonePose()[TargetBoneIdx];
				const FTransform InvSourceRest = SourceRest.Inverse();

				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					const int32 BodyFrame = FMath::Min(Frame, BodyNumFrames - 1);
					const FTransform LocalTransform = BodyModel->GetBoneTrackTransform(BoneName, FFrameNumber(BodyFrame));
					const FTransform Rebased = TargetRest * (InvSourceRest * LocalTransform);

					Positions.Add(Rebased.GetTranslation());
					Rotations.Add(Rebased.GetRotation());
					Scales.Add(Rebased.GetScale3D());
				}
			}
		}
	}

	if (FaceAnim)
	{
		IAnimationDataModel* FaceModel = FaceAnim->GetDataModelInterface().GetInterface();
		USkeleton* FaceSkeleton = FaceAnim->GetSkeleton();

		if (!FaceModel)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: FaceAnim '{FaceAnim}' has no data model - skipping face tracks", FaceAnim->GetName());
		}
		else if (!FaceSkeleton)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: FaceAnim '{FaceAnim}' has no skeleton - skipping face tracks", FaceAnim->GetName());
		}
		else
		{
			TArray<FName> FaceTrackNames;
			FaceModel->GetBoneTrackNames(FaceTrackNames);

			// If FaceRootBoneName is set, restrict face tracks to that bone and its children.
			// This prevents face bake data from overriding body animation on shared bones
			// (e.g. neck, spine) that the body animation should own.
			if (FaceRootBoneName != NAME_None)
			{
				const FReferenceSkeleton& FaceRefSkel = FaceSkeleton->GetReferenceSkeleton();
				const int32 FaceRootBoneIdx = FaceRefSkel.FindBoneIndex(FaceRootBoneName);

				if (FaceRootBoneIdx != INDEX_NONE)
				{
					FaceTrackNames.RemoveAll([&](const FName& BoneName)
					{
						const int32 BoneIdx = FaceRefSkel.FindBoneIndex(BoneName);
						return BoneIdx == INDEX_NONE || !FaceRefSkel.BoneIsChildOf(BoneIdx, FaceRootBoneIdx);
					});
					if (!FaceTrackNames.Contains(FaceRootBoneName))
					{
						FaceTrackNames.AddUnique(FaceRootBoneName);
					}
				}
				else
				{
					UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "MergeAnimations: FaceRootBoneName '{FaceRootBoneName}' not found in face skeleton - using all face tracks",
						FaceRootBoneName.ToString());
				}
			}

			// If the face animation has a RetargetSourceAsset, its stored bone track data is
			// encoded relative to that retarget source mesh's rest pose, not the skeleton's.
			// Use it as the source rest reference so our change-of-basis matches what the
			// runtime would do when evaluating the animation on the source skeleton.
			const USkeletalMesh* FaceRetargetSourceMesh = FaceAnim->GetRetargetSourceAsset().LoadSynchronous();
			const FReferenceSkeleton& SourceRefSkel = FaceRetargetSourceMesh
				? FaceRetargetSourceMesh->GetRefSkeleton()
				: FaceSkeleton->GetReferenceSkeleton();
			const FReferenceSkeleton& TargetRefSkel = TargetSkeleton->GetReferenceSkeleton();

			for (const FName& BoneName : FaceTrackNames)
			{
				const int32 TargetBoneIdx = TargetRefSkel.FindBoneIndex(BoneName);
				const int32 SourceBoneIdx = SourceRefSkel.FindBoneIndex(BoneName);

				if (TargetBoneIdx == INDEX_NONE || SourceBoneIdx == INDEX_NONE)
				{
					continue;
				}

				TArray<FVector>& Positions = PositionKeys.Add(BoneName);
				TArray<FQuat>& Rotations = RotationKeys.Add(BoneName);
				TArray<FVector>& Scales = ScaleKeys.Add(BoneName);
				Positions.Reserve(NumFrames);
				Rotations.Reserve(NumFrames);
				Scales.Reserve(NumFrames);

				const FTransform SourceRest = SourceRefSkel.GetRawRefBonePose()[SourceBoneIdx];
				const FTransform TargetRest = TargetRefSkel.GetRawRefBonePose()[TargetBoneIdx];
				const FTransform InvSourceRest = SourceRest.Inverse();

				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					const FTransform LocalTransform = FaceModel->GetBoneTrackTransform(BoneName, FFrameNumber(Frame));
					const FTransform Rebased = TargetRest * (InvSourceRest * LocalTransform);

					Positions.Add(Rebased.GetTranslation());
					Rotations.Add(Rebased.GetRotation());
					Scales.Add(Rebased.GetScale3D());
				}
			}
		}
	}

	UAnimSequence* OutAnim = NewObject<UAnimSequence>(Outer, *AnimAssetName, RF_Public);
	OutAnim->SetSkeleton(TargetSkeleton);
	OutAnim->SetPreviewMesh(TargetSkeleton->GetAssetPreviewMesh(OutAnim));
	OutAnim->bEnableRootMotion = true;
	OutAnim->bForceRootLock = true;

	IAnimationDataController& Controller = OutAnim->GetController();
	Controller.OpenBracket(NSLOCTEXT("MetaHumanCrowdEditorPipeline", "MergeAnim", "Merge Animations"));
	Controller.InitializeModel();
	Controller.SetFrameRate(FrameRate);
	Controller.SetNumberOfFrames(FFrameNumber(NumFrames - 1));

	for (const TPair<FName, TArray<FVector>>& It : PositionKeys)
	{
		const FName& BoneName = It.Key;
		Controller.AddBoneCurve(BoneName);
		Controller.SetBoneTrackKeys(BoneName, It.Value, RotationKeys[BoneName], ScaleKeys[BoneName]);
	}

	Controller.NotifyPopulated();
	Controller.CloseBracket();

	OutAnim->PostEditChange();
	OutAnim->MarkPackageDirty();

	return OutAnim;
}

} // namespace UE::MetaHuman::CrowdEditorUtilities
