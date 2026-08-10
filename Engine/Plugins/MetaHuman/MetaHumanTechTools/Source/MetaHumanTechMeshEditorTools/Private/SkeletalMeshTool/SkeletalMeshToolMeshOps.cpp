// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"

#include "MetaHumanTechMeshEditorToolsLog.h"
#include "MetaHumanSkeletalMeshUtils.h"
#include "MetaHumanMeshMerge.h"

#include "SkelMeshDNAUtils.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "AnimationRuntime.h"
#include "SkeletalMeshAttributes.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "Algo/Transform.h"

namespace UE::MetaHuman::MeshOps
{
	static constexpr bool bOutfitResizingRequiresNormals = false;

	// Map DNA joints to skeletal-mesh bone indices through IDNAReader. This avoids a
	// raw dna::Reader / RigLogicLib dependency.
	static void MapJoints(const USkeletalMesh* InTargetSkelMesh, const IDNAReader* InDNAReader, TArray<int32>& OutRLJointToUEBoneIndices)
	{
		const FReferenceSkeleton* RefSkeleton = &InTargetSkelMesh->GetRefSkeleton();
		const uint16 JointCount = InDNAReader->GetJointCount();

		OutRLJointToUEBoneIndices.Empty(JointCount);
		for (uint16 JointIndex = 0; JointIndex < JointCount; ++JointIndex)
		{
			const FString BoneNameString = InDNAReader->GetJointName(JointIndex);
			const FName BoneName{ *BoneNameString };
			const int32 BoneIndex = RefSkeleton->FindBoneIndex(BoneName);
			OutRLJointToUEBoneIndices.Add(BoneIndex);
		}
	}

	// Return the number of vertices in a static-mesh LOD.
	static int32 GetNumberOfVertices(const UStaticMesh* InTemplateStaticMesh, int32 InLodIndex)
	{
		int32 NumVertices = 0;
		if (FMeshDescription* MeshDescription = InTemplateStaticMesh->GetMeshDescription(InLodIndex))
		{
			FStaticMeshAttributes Attributes(*MeshDescription);
			NumVertices = Attributes.GetVertexPositions().GetNumElements();
		}
		return NumVertices;
	}

	// ------------------------------------------------------------------------
	// Mesh reproduction
	// ------------------------------------------------------------------------
	void ReproduceFaceMesh(USkeletalMesh* InFaceMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, const FFaceState& InFaceState, const FMetaHumanRigEvaluatedState& InVerticesAndNormals, ELodUpdateOption InUpdateOption, USkeletalMesh* InPreviewMergedHeadAndBody, const FMergedMeshMapping* InPreviewMergedMeshMapping)
	{
		FMetaHumanSkeletalMeshUtils::UpdateLODModelVertexPositions(
			InFaceMesh,
			InVerticesAndNormals,
			InFaceState,
			*InFaceDnaMap,
			InUpdateOption,
			EVertexPositionsAndNormals::Both,
			InPreviewMergedHeadAndBody,
			InPreviewMergedMeshMapping,
			bOutfitResizingRequiresNormals);

		const bool bRebuildTangents = true;
		USkelMeshDNAUtils::RebuildRenderData_VertexPosition(InFaceMesh, bRebuildTangents);

		// The UCLASS broadcasts after reproduction completes so MeshOps cannot expose a partially updated face mesh.
	}

	// Update body ref-pose joints from state values so groom physics can track them, then restore the body.
	// Only the head keeps the joint update needed for grooms. The mapping uses IDNAReader.
	// State values update groom physics, then the body is restored. The head needs the temporary joint update.
	void UpdateBodyMeshNeutralJointsFromState(USkeletalMesh* InBodyMesh, const FBodyState& InBodyState)
	{
		TSharedPtr<IDNAReader> BodyDNAReader = USkelMeshDNAUtils::GetDNAReader(InBodyMesh);
		if (!BodyDNAReader)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Unable to update body DNA. Body skeletal mesh does not contain DNA Asset User Data."));
			return;
		}

		USkeletalMesh* InSkelMesh = InBodyMesh;
		TArray<int32> RLJointToUEBoneIndices;
		MapJoints(InSkelMesh, BodyDNAReader.Get(), RLJointToUEBoneIndices);

		TArray<FTransform> RawBonePose;
		const EMetaHumanCharacterOrientation InCharacterOrientation = EMetaHumanCharacterOrientation::Y_UP;

		{	// Scoping of RefSkelModifier
			FReferenceSkeletonModifier RefSkelModifier(InSkelMesh->GetRefSkeleton(), InSkelMesh->GetSkeleton());

			RawBonePose = InSkelMesh->GetRefSkeleton().GetRawRefBonePose();

			TArray<FTransform> ComponentTransforms;
			FAnimationRuntime::FillUpComponentSpaceTransforms(InSkelMesh->GetRefSkeleton(), RawBonePose, ComponentTransforms);

			const TArray<FMeshBoneInfo>& RawBoneInfo = InSkelMesh->GetRefSkeleton().GetRawRefBoneInfo();

			// A state/DNA topology mismatch must not read past the joint mapping. Clamp to the
			// mapped count and skip joints with no bone in this skeleton instead of indexing with INDEX_NONE.
			const int32 NumMappedJoints = FMath::Min<int32>(InBodyState.GetNumberOfJoints(), RLJointToUEBoneIndices.Num());
			if (NumMappedJoints < InBodyState.GetNumberOfJoints())
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Body state reports %d joints but the mesh DNA maps only %d; the extra joints are ignored."),
					InBodyState.GetNumberOfJoints(), NumMappedJoints);
			}

			for (int32 JointIndex = 0; JointIndex < NumMappedJoints; JointIndex++)
			{
				const int32 BoneIndex = RLJointToUEBoneIndices[JointIndex];
				if (BoneIndex == INDEX_NONE)
				{
					continue;
				}
				const uint16 DnaJointIndex = static_cast<uint16>(JointIndex);

				FTransform DNATransform = FTransform::Identity;

				FVector3f FloatTranslation;
				FRotator3f FloatRotation;
				InBodyState.GetNeutralJointTransform(DnaJointIndex, FloatTranslation, FloatRotation);

				const FVector Translation(FloatTranslation.X, -FloatTranslation.Y, FloatTranslation.Z);
				const FRotator Rotation(-FloatRotation.Yaw, -FloatRotation.Roll, FloatRotation.Pitch);

				if (BodyDNAReader->GetJointParentIndex(DnaJointIndex) == DnaJointIndex) // highest joint of the DNA
				{
					if (InCharacterOrientation == EMetaHumanCharacterOrientation::Y_UP)
					{
						FQuat YUpToZUpRotation = FQuat(FRotator(0, 0, 90));
						FQuat ComponentRotation = YUpToZUpRotation * FQuat(Rotation);

						DNATransform.SetTranslation(FVector(Translation.X, Translation.Z, -Translation.Y));
						DNATransform.SetRotation(ComponentRotation);
					}
					else if (InCharacterOrientation == EMetaHumanCharacterOrientation::Z_UP)
					{
						DNATransform.SetTranslation(Translation);
						DNATransform.SetRotation(Rotation.Quaternion());
					}
					else
					{
						check(false);
					}

					ComponentTransforms[BoneIndex] = DNATransform;
				}
				else
				{
					DNATransform.SetTranslation(Translation);
					DNATransform.SetRotation(Rotation.Quaternion());

					if (ensure(RawBoneInfo[BoneIndex].ParentIndex != INDEX_NONE))
					{
						ComponentTransforms[BoneIndex] = DNATransform * ComponentTransforms[RawBoneInfo[BoneIndex].ParentIndex];
					}
				}

				ComponentTransforms[BoneIndex].NormalizeRotation();
			}

			for (int32 BoneIndex = 0; BoneIndex < RawBoneInfo.Num(); BoneIndex++)
			{
				FTransform LocalTransform;

				if (BoneIndex == 0)
				{
					LocalTransform = ComponentTransforms[BoneIndex];
				}
				else
				{
					LocalTransform = ComponentTransforms[BoneIndex].GetRelativeTransform(ComponentTransforms[RawBoneInfo[BoneIndex].ParentIndex]);
				}

				LocalTransform.NormalizeRotation();

				RefSkelModifier.UpdateRefPoseTransform(BoneIndex, LocalTransform);
			}
		}

		// Restore the body because only the head needs the joint update for grooms.
		{
			FReferenceSkeletonModifier RefSkelModifier(InSkelMesh->GetRefSkeleton(), InSkelMesh->GetSkeleton());
			for (int32 BoneIndex = 0; BoneIndex < RawBonePose.Num(); BoneIndex++)
			{
				RefSkelModifier.UpdateRefPoseTransform(BoneIndex, RawBonePose[BoneIndex]);
			}
		}
	}

	// Reproduce the body mesh and optionally update its DNA state. When the flag is false, the neutral/reference-pose joint data is written temporarily and restored before return; this mutation window is not thread-safe.
	void ReproduceBodyMesh(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FBodyState& InBodyState, const FMetaHumanRigEvaluatedState& InVerticesAndNormals, ELodUpdateOption InUpdateOption, bool bInUpdateDnaState, USkeletalMesh* InPreviewMergedHeadAndBody, const FMergedMeshMapping* InPreviewMergedMeshMapping)
	{
		FMetaHumanSkeletalMeshUtils::UpdateLODModelVertexPositions(
			InBodyMesh,
			InVerticesAndNormals,
			InBodyState,
			*InBodyDnaMap,
			InUpdateOption,
			EVertexPositionsAndNormals::Both,
			InPreviewMergedHeadAndBody,
			InPreviewMergedMeshMapping,
			bOutfitResizingRequiresNormals);

		const bool bRebuildTangents = true;
		USkelMeshDNAUtils::RebuildRenderData_VertexPosition(InBodyMesh, bRebuildTangents);

		if (bInUpdateDnaState)
		{
			// Build DNA from state and update the skeletal mesh.
			if (TSharedPtr<IDNAReader> DNAReader = USkelMeshDNAUtils::GetDNAReader(InBodyMesh))
			{
				TSharedRef<IDNAReader> StateDnaReader = InBodyState.StateToDna(DNAReader->Unwrap());

				const FMetaHumanSkeletalMeshUtils::EUpdateFlags UpdateFlags =
					FMetaHumanSkeletalMeshUtils::EUpdateFlags::Joints |
					FMetaHumanSkeletalMeshUtils::EUpdateFlags::SkinWeights |
					FMetaHumanSkeletalMeshUtils::EUpdateFlags::DNA;

				TSharedRef<FDNAToSkelMeshMap> BodyDnaMapRef = InBodyDnaMap.ToSharedRef();
				FMetaHumanSkeletalMeshUtils::UpdateSkelMeshFromDNA(
					StateDnaReader,
					UpdateFlags,
					BodyDnaMapRef,
					EMetaHumanCharacterOrientation::Y_UP,
					InBodyMesh);
				// UpdateSkelMeshFromDNA can replace map internals during mesh mutation; preserve that rebuilt mapping for subsequent updates.
				*InBodyDnaMap = *BodyDnaMapRef;
			}
			else
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Unable to update body DNA. Body skeletal mesh does not contain DNA Asset User Data."));
			}
		}
		else
		{
			UpdateBodyMeshNeutralJointsFromState(InBodyMesh, InBodyState);
		}
	}

	void UpdateBindPose(USkeletalMesh* InSourceBodyMesh, USkeletalMesh* InTargetFaceMesh)
	{
		FMetaHumanSkeletalMeshUtils::UpdateBindPoseFromSource(InSourceBodyMesh, InTargetFaceMesh);
	}

	// The state must already be installed by the UCLASS; this function only reproduces mesh data and optional neutral data. Preview mutation requires both preview mesh and mapping to be valid; a missing mapping prevents a valid preview update. This function never broadcasts.
	// FaceFromBodyCore result into LiveState and evaluates before calling this.
	void ReproduceFaceAfterBody(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, const FFaceState& InInstalledFaceState, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, ELodUpdateOption InUpdateOption, bool bInUpdateNeutral, USkeletalMesh* InPreviewMergedHeadAndBody, const FMergedMeshMapping* InPreviewMergedMeshMapping)
	{
		ReproduceFaceMesh(InFaceMesh, InFaceDnaMap, InInstalledFaceState, InFaceVerticesAndNormals, InUpdateOption, InPreviewMergedHeadAndBody, InPreviewMergedMeshMapping);

		if (bInUpdateNeutral)
		{
			UpdateBindPose(InBodyMesh, InFaceMesh);
		}
	}

	// ------------------------------------------------------------------------
	// Neck adaptation
	// ------------------------------------------------------------------------
	FNeckAdaptInputs SnapshotNeckAdaptInputs(USkeletalMesh* InCombinedHeadBodyMesh, TSharedRef<IDNAReader> InCombinedArchetypeDna)
	{
		FNeckAdaptInputs Result;

		check(InCombinedHeadBodyMesh);

		// A transient merge can produce a mesh without a LOD0 mesh description; the snapshot reads it, so
		// bail with EMPTY inputs (callers premise-check them) instead of dereferencing null further down.
		FMeshDescription* MeshDescription = InCombinedHeadBodyMesh->GetMeshDescription(0);
		if (!MeshDescription)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Unable to snapshot neck-adapt inputs: combined mesh '%s' has no LOD0 mesh description."), *InCombinedHeadBodyMesh->GetName());
			return Result;
		}

		TArray<FTransform> RawBonePose = InCombinedHeadBodyMesh->GetRefSkeleton().GetRawRefBonePose();

		// NOTE: TSharedRef<T>::Get() returns T& (unlike TSharedPtr::Get(), which returns T*) — take its address.
		FDNAToSkelMeshMap CombinedBodyDNAMapping;
		CombinedBodyDNAMapping.InitBaseMesh(&InCombinedArchetypeDna.Get(), InCombinedHeadBodyMesh);
		CombinedBodyDNAMapping.MapJoints(&InCombinedArchetypeDna.Get());

		// Component-space transforms of the current ref pose.
		TArray<FTransform> ComponentTransforms;
		FAnimationRuntime::FillUpComponentSpaceTransforms(InCombinedHeadBodyMesh->GetRefSkeleton(), RawBonePose, ComponentTransforms);

		{
			// Map UE skeleton bones to DNA joints.
			TArray<FTransform> FilteredComponentTransforms;
			FilteredComponentTransforms.Reserve(ComponentTransforms.Num());
			for (int32 JointIndex = 0; JointIndex < InCombinedArchetypeDna->GetJointCount(); ++JointIndex)
			{
				const int32 BoneIndex = CombinedBodyDNAMapping.GetUEBoneIndex(JointIndex);
				if (BoneIndex != INDEX_NONE)
				{
					FilteredComponentTransforms.Add(ComponentTransforms[BoneIndex]);
				}
			}
			Swap(ComponentTransforms, FilteredComponentTransforms);
		}

		Result.BodyJoints.Reserve(ComponentTransforms.Num());
		Algo::Transform(ComponentTransforms, Result.BodyJoints, [](FTransform CompTransform)
			{
				// Convert UE left-hand Z-up to DNA right-hand Z-up (internal titan representation).
				FQuat Rot(FRotator(0.f, 180.f, 0.f));
				CompTransform.SetLocation(Rot.RotateVector(CompTransform.GetLocation()));
				CompTransform.ConcatenateRotation(Rot);
				CompTransform.NormalizeRotation();
				return FMatrix44f(CompTransform.ToMatrixWithScale());
			});

		// The snapshot owns its copied vertices, so later mesh mutation cannot change the inputs used by AdaptNeckState.
		FSkeletalMeshConstAttributes Attributes(*MeshDescription);
		TVertexAttributesConstRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();

		Result.CombinedVertices.Reserve(VertexPositions.GetNumElements());
		Algo::Transform(MeshDescription->Vertices().GetElementIDs(),
			Result.CombinedVertices,
			[&VertexPositions](const FVertexID& VertexID)
			{
				FVector3f V = VertexPositions[VertexID];
				// Flip Y to match the internal titan right-hand Z-up representation.
				V.Y = -V.Y;
				return V;
			});

		return Result;
	}

	TSharedRef<FFaceState> AdaptNeckState(const FFaceState& InFaceState, const FNeckAdaptInputs& InInputs)
	{
		// Snapshotting keeps mesh reads separate from this pure state transform; callers receive a new face state.
		TSharedRef<FFaceState> AdaptNeckStateRef = MakeShared<FFaceState>(InFaceState);

		FMetaHumanCharacterIdentity::FSettings AdaptNeckSettings = AdaptNeckStateRef->GetSettings();
		AdaptNeckSettings.SetCompatibilityEvaluation(true);
		AdaptNeckSettings.LockBodyFaceState(false);

		AdaptNeckStateRef->SetSettings(AdaptNeckSettings);
		AdaptNeckStateRef->SetBodyJointsAndBodyFaceVertices(InInputs.BodyJoints, InInputs.CombinedVertices);
		AdaptNeckStateRef->AdaptNeck();

		return AdaptNeckStateRef;
	}

	// ------------------------------------------------------------------------
	// Apply DNA to mesh
	// ------------------------------------------------------------------------
	void ApplyDnaToFaceMeshJointsOnly(USkeletalMesh* InFaceMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, TSharedRef<IDNAReader> InMergedDna)
	{
		const FMetaHumanSkeletalMeshUtils::EUpdateFlags SkelMeshUpdateFlags =
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::Joints |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::DNA |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::SkinWeights;

		TSharedRef<FDNAToSkelMeshMap> FaceDnaMapRef = InFaceDnaMap.ToSharedRef();
		FMetaHumanSkeletalMeshUtils::UpdateSkelMeshFromDNA(InMergedDna, SkelMeshUpdateFlags, FaceDnaMapRef, EMetaHumanCharacterOrientation::Y_UP, InFaceMesh);
		*InFaceDnaMap = *FaceDnaMapRef;
	}

	bool UpdateBodyMeshFromDnaInPlace(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, TSharedRef<IDNAReader> InBodyDNAReader)
	{
		if (!FMetaHumanSkeletalMeshUtils::CheckDNACompatibility(USkelMeshDNAUtils::GetDNAReader(InBodyMesh).Get(), InBodyDNAReader.ToSharedPtr().Get()))
		{
			return false;
		}

		constexpr FMetaHumanSkeletalMeshUtils::EUpdateFlags UpdateFlags =
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::BaseMesh |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::Joints |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::SkinWeights |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::DNA;

		TSharedRef<FDNAToSkelMeshMap> BodyDnaMapRef = InBodyDnaMap.ToSharedRef();
		FMetaHumanSkeletalMeshUtils::UpdateSkelMeshFromDNA(InBodyDNAReader, UpdateFlags, BodyDnaMapRef, EMetaHumanCharacterOrientation::Y_UP, InBodyMesh);
		*InBodyDnaMap = *BodyDnaMapRef;
		return true;
	}

	// Update a non-fixed body mesh from DNA for a build. Delegated failures are not reported, so partial mesh or map mutation may remain.
	void UpdateBodyMeshFromDnaForBuild(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, TSharedRef<IDNAReader> InBodyDNAReader, const FBodyState& InBodyState)
	{
		const FMetaHumanSkeletalMeshUtils::EUpdateFlags UpdateFlags =
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::BaseMesh |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::Joints |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::SkinWeights |
			FMetaHumanSkeletalMeshUtils::EUpdateFlags::DNA;

		TSharedRef<FDNAToSkelMeshMap> BodyDnaMapRef = InBodyDnaMap.ToSharedRef();
		FMetaHumanSkeletalMeshUtils::UpdateSkelMeshFromDNA(InBodyDNAReader, UpdateFlags, BodyDnaMapRef, EMetaHumanCharacterOrientation::Y_UP, InBodyMesh);
		*InBodyDnaMap = *BodyDnaMapRef;

		// Update the vertex normals from the state.
		const FMetaHumanRigEvaluatedState BodyVerticesAndVertexNormals = InBodyState.GetVerticesAndVertexNormals();
		FMetaHumanSkeletalMeshUtils::UpdateLODModelVertexPositions(InBodyMesh, BodyVerticesAndVertexNormals, InBodyState, *InBodyDnaMap, ELodUpdateOption::All, EVertexPositionsAndNormals::NormalsOnly);
		USkelMeshDNAUtils::RebuildRenderData(InBodyMesh);
		FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModel(InBodyMesh);
	}

	// ------------------------------------------------------------------------
	// Conform iteration writes and debug bones
	// ------------------------------------------------------------------------
	bool UpdateMeshesFromConformIteration(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FFaceState& InFaceState, const FBodyState& InBodyState, const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, const TArray<FVector3f>& InJointPositions, const TArray<FRotator3f>& InJointRotations, TArray<FTransform>& OutDebugBoneTransforms)
	{
		// Reset on entry so a caller reading the out-array after a false return finds it empty. Both body and face reproduction below use LOD0Only regardless of other reproduction options,
		OutDebugBoneTransforms.Reset();

		TSharedPtr<IDNAReader> DNAReader = USkelMeshDNAUtils::GetDNAReader(InBodyMesh);
		if (!DNAReader)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Unable to update meshes from conform iteration. Body skeletal mesh does not contain DNA Asset User Data."));
			return false;
		}

		TArray<FTransform> JointComponentTransforms = FMetaHumanSkeletalMeshUtils::GetUECoordinateComponentTransforms(
			InBodyMesh,
			DNAReader,
			InJointPositions,
			InJointRotations,
			InBodyDnaMap.Get(),
			EMetaHumanCharacterOrientation::Y_UP);

		OutDebugBoneTransforms = JointComponentTransforms;

		FMetaHumanSkeletalMeshUtils::UpdateLODModelVertexPositions(
			InBodyMesh,
			InBodyVerticesAndNormals,
			InBodyState,
			*InBodyDnaMap,
			ELodUpdateOption::LOD0Only,
			EVertexPositionsAndNormals::Both);

		const bool bRebuildTangents = true;
		USkelMeshDNAUtils::RebuildRenderData_VertexPosition(InBodyMesh, bRebuildTangents);

		FMetaHumanSkeletalMeshUtils::UpdateLODModelVertexPositions(
			InFaceMesh,
			InFaceVerticesAndNormals,
			InFaceState,
			*InFaceDnaMap,
			ELodUpdateOption::LOD0Only,
			EVertexPositionsAndNormals::Both);

		USkelMeshDNAUtils::RebuildRenderData_VertexPosition(InFaceMesh, bRebuildTangents);

		return true;
	}

	void GetDebugBoneTransforms(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FBodyState& InBodyState, TArray<FTransform>& OutDebugBoneTransforms)
	{
		// Reset on entry so the skip path below does not hand back stale caller data.
		OutDebugBoneTransforms.Reset();

		if (TSharedPtr<IDNAReader> DNAReader = USkelMeshDNAUtils::GetDNAReader(InBodyMesh))
		{
			// Refresh the joint mapping explicitly because the shared map is mutable here.
			InBodyDnaMap->MapJoints(DNAReader.Get());

			TArray<FVector3f> JointTranslations;
			TArray<FRotator3f> JointRotations;
			InBodyState.GetNeutralJointTransforms(InBodyState.CopyComponentPose(), JointTranslations, JointRotations);
			OutDebugBoneTransforms = FMetaHumanSkeletalMeshUtils::GetUECoordinateComponentTransforms(
				InBodyMesh,
				DNAReader,
				JointTranslations,
				JointRotations,
				InBodyDnaMap.Get(),
				EMetaHumanCharacterOrientation::Y_UP);
		}
		else
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Unable to compute debug bone transforms. Body skeletal mesh does not contain DNA Asset User Data."));
		}
	}

	// ------------------------------------------------------------------------
	// Physics
	// ------------------------------------------------------------------------
	void UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*> InPhysicsAsset, const FBodyState& InBodyState)
	{
		for (TObjectPtr<USkeletalBodySetup> BodySetup : InPhysicsAsset->SkeletalBodySetups)
		{
			TArray<PhysicsBodyVolume> PhysicsBodyVolumes = InBodyState.GetPhysicsBodyVolumes(BodySetup->BoneName);
			if (!PhysicsBodyVolumes.IsEmpty())
			{
				// Element edits participate in the same transaction as the constraint snaps below (the
				// constraint loop always called Modify; the body setups used to be left out of it).
				BodySetup->Modify();
			}

			for (int32 PhysicsBodyIndex = 0; PhysicsBodyIndex < PhysicsBodyVolumes.Num(); PhysicsBodyIndex++)
			{
				if (PhysicsBodyIndex < BodySetup->AggGeom.SphylElems.Num())
				{
					FKSphylElem& SphylElem = BodySetup->AggGeom.SphylElems[PhysicsBodyIndex];
					FTransform BodyTransform = SphylElem.GetTransform();
					BodyTransform.SetTranslation(PhysicsBodyVolumes[PhysicsBodyIndex].Center);
					SphylElem.SetTransform(BodyTransform);

					FVector BoxExtentsVector = PhysicsBodyVolumes[PhysicsBodyIndex].Extent;

					FVector AxisZ = BodyTransform.GetRotation().GetAxisZ().GetAbs();
					if (AxisZ.Z > AxisZ.Y && AxisZ.Z > AxisZ.X)
					{
						SphylElem.Radius = FMath::Max(FMath::Abs(BoxExtentsVector[0]), FMath::Abs(BoxExtentsVector[1])) * 0.5;
						SphylElem.Length = FMath::Max(FMath::Abs(BoxExtentsVector[2]) - (2 * SphylElem.Radius), 0);
					}
					else if (AxisZ.Y > AxisZ.X && AxisZ.Y > AxisZ.Z)
					{
						SphylElem.Radius = FMath::Max(FMath::Abs(BoxExtentsVector[0]), FMath::Abs(BoxExtentsVector[2])) * 0.5;
						SphylElem.Length = FMath::Max(FMath::Abs(BoxExtentsVector[1]) - (2 * SphylElem.Radius), 0);
					}
					else
					{
						SphylElem.Radius = FMath::Max(FMath::Abs(BoxExtentsVector[1]), FMath::Abs(BoxExtentsVector[2])) * 0.5;
						SphylElem.Length = FMath::Max(FMath::Abs(BoxExtentsVector[0]) - (2 * SphylElem.Radius), 0);
					}
				}
				// Volumes fill the sphyl elements first and then CONTINUE into the box elements: the box
				// index is offset by the sphyl count so the leading boxes are reachable (the global volume
				// index used to leave BoxElems[0..SphylCount-1] unwritable whenever a sphyl existed).
				else if (const int32 BoxIndex = PhysicsBodyIndex - BodySetup->AggGeom.SphylElems.Num(); BoxIndex < BodySetup->AggGeom.BoxElems.Num())
				{
					FKBoxElem& BoxElem = BodySetup->AggGeom.BoxElems[BoxIndex];
					// Preserve the authored element transform and move only the translation, the same way
					// the sphyl branch does (a fresh FTransform used to discard the authored rotation).
					FTransform BodyTransform = BoxElem.GetTransform();
					BodyTransform.SetTranslation(PhysicsBodyVolumes[PhysicsBodyIndex].Center);
					BoxElem.SetTransform(BodyTransform);

					// Titan reports Extent as a FULL size (boxMax - boxMin) and FKBoxElem stores full
					// sizes, so the assignment is verbatim; the sphyl radius above halves it for the same
					// reason.
					BoxElem.X = PhysicsBodyVolumes[PhysicsBodyIndex].Extent.X;
					BoxElem.Y = PhysicsBodyVolumes[PhysicsBodyIndex].Extent.Y;
					BoxElem.Z = PhysicsBodyVolumes[PhysicsBodyIndex].Extent.Z;
				}
				else
				{
					UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("Physics volume %d for bone '%s' has no sphyl/box element to receive it and was skipped."),
						PhysicsBodyIndex, *BodySetup->BoneName.ToString());
				}
			}
		}

		for (UPhysicsConstraintTemplate* ConstraintSetup : InPhysicsAsset->ConstraintSetup)
		{
			bool bIsUserConstraint = (ConstraintSetup->DefaultInstance.JointName == TEXT("UserConstraint")) || (ConstraintSetup->DefaultInstance.JointName == TEXT("UserConstraint_0"));
			if (!bIsUserConstraint)
			{
				ConstraintSetup->Modify();
				ConstraintSetup->DefaultInstance.SnapTransformsToDefault(EConstraintTransformComponentFlags::AllPosition, InPhysicsAsset);
			}
		}
	}

	// ------------------------------------------------------------------------
	// Combined mesh. This function delegates to the asset-creating merge path; callers handle measurement user data.
	// ------------------------------------------------------------------------
	USkeletalMesh* CreateCombinedFaceAndBodyMesh(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, const FString& InAssetPathAndName)
	{
		return FMetaHumanCharacterMeshMerge::MergeHeadAndBody_CreateAsset(InFaceMesh, InBodyMesh, InAssetPathAndName);
	}

	// ------------------------------------------------------------------------
	// Template-mesh conforming extraction. Non-editor builds skip editor-only extraction and return Success with empty outputs.
	// Archetype DNA readers travel on the identity models.
	// ------------------------------------------------------------------------
	EImportErrorCode GetDataForConforming(const FIdentityModels& InIdentityModels, const UMetaHumanSkeletalMeshTool::FConformTemplateMeshes& InTemplateMeshes, const UMetaHumanSkeletalMeshTool::FImportFromTemplateParams& InImportParams, TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& OutVertices)
	{
		// Emptied on entry and repopulated only on success, so every non-Success return leaves the out-map
		// EMPTY (the GeneralError path used to keep caller-seeded contents, and the static-mesh failure
		// paths used to keep already-extracted parts).
		OutVertices.Empty();

		UObject* InTemplateMesh = InTemplateMeshes.TemplateMesh;
		UObject* InTemplateLeftEyeMesh = InTemplateMeshes.TemplateLeftEyeMesh;
		UObject* InTemplateRightEyeMesh = InTemplateMeshes.TemplateRightEyeMesh;
		UObject* InTemplateTeethMesh = InTemplateMeshes.TemplateTeethMesh;
#if WITH_EDITOR
		const int32 Template2MHLODIndex = 0;
		const int32 Template2MHHeadMeshIndex = 0;
		const int32 Template2MHTeethIndex = 1;
		const int32 Template2MHEyeLeftIndex = 3;
		const int32 Template2MHEyeRightIndex = 4;

		TSharedPtr<IDNAReader> ArchetypeDnaReader = InIdentityModels.FaceArchetypeDna;   
		if (!ArchetypeDnaReader)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to get archetype DNA reader"));
			return EImportErrorCode::GeneralError;
		}

		const int32 NumHeadMeshVertices = StateOps::GetNumFaceLOD0MeshVertices(InIdentityModels, EHeadFitToTargetMeshes::Head);
		const int32 NumEyeMeshVertices = StateOps::GetNumFaceLOD0MeshVertices(InIdentityModels, EHeadFitToTargetMeshes::LeftEye);
		const int32 NumTeethMeshVertices = StateOps::GetNumFaceLOD0MeshVertices(InIdentityModels, EHeadFitToTargetMeshes::Teeth);

		TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> Result;

		TArray<int32> MeshIndices = { Template2MHHeadMeshIndex };
		TArray<EHeadFitToTargetMeshes> MeshTypes{ EHeadFitToTargetMeshes::Head };
		if (InImportParams.bUseEyeMeshes)
		{
			MeshIndices.Add(Template2MHEyeLeftIndex);
			MeshIndices.Add(Template2MHEyeRightIndex);
			MeshTypes.Add(EHeadFitToTargetMeshes::LeftEye);
			MeshTypes.Add(EHeadFitToTargetMeshes::RightEye);
		}
		if (InImportParams.bUseTeethMesh)
		{
			MeshIndices.Add(Template2MHTeethIndex);
			MeshTypes.Add(EHeadFitToTargetMeshes::Teeth);
		}

		if (USkeletalMesh* TemplateSkeletalMesh = Cast<USkeletalMesh>(InTemplateMesh))
		{
			// Owned locally: CreateMapForUpdatingNeutralMesh heap-allocates and the map is only needed for
			// this extraction (it used to leak on every call).
			if (const TUniquePtr<FDNAToSkelMeshMap> DNAToSkelMeshMap{ USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(ArchetypeDnaReader.Get(), TemplateSkeletalMesh) })
			{
				for (int32 Mesh = 0; Mesh < MeshIndices.Num(); ++Mesh)
				{
					TArray<FVector3f> CurVertices;
					if (InImportParams.bMatchVerticesByUVs)
					{
						if (!FMetaHumanSkeletalMeshUtils::GetUVCorrespondingSkeletalMeshVertices(TemplateSkeletalMesh, Template2MHLODIndex, DNAToSkelMeshMap.Get(), ArchetypeDnaReader, MeshIndices[Mesh], CurVertices))
						{
							return EImportErrorCode::InvalidInputData;
						}
					}
					else
					{
						if (!FMetaHumanSkeletalMeshUtils::GetSkeletalMeshVertices(TemplateSkeletalMesh, Template2MHLODIndex, DNAToSkelMeshMap.Get(), MeshIndices[Mesh], CurVertices))
						{
							return EImportErrorCode::InvalidInputData;
						}
					}

					Result.Add(MeshTypes[Mesh], MoveTemp(CurVertices));
				}
			}
			else
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to create DNA to skel mesh map"));
				return EImportErrorCode::GeneralError;
			}
		}
		else if (UStaticMesh* TemplateStaticMesh = Cast<UStaticMesh>(InTemplateMesh))
		{
			auto GetStaticMeshVertices = [&](UStaticMesh* InStaticMesh, int32 InDNAMeshIndex, int32 InExpectedNumVertices, TArray<FVector3f>& OutStaticMeshVertices) -> bool
			{
				if (InImportParams.bMatchVerticesByUVs)
				{
					return FMetaHumanSkeletalMeshUtils::GetUVCorrespondingStaticMeshVertices(InStaticMesh, Template2MHLODIndex, ArchetypeDnaReader, InDNAMeshIndex, OutStaticMeshVertices);
				}

				if (GetNumberOfVertices(InStaticMesh, Template2MHLODIndex) != InExpectedNumVertices)
				{
					return false;
				}

				return FMetaHumanSkeletalMeshUtils::GetStaticMeshVertices(InStaticMesh, Template2MHLODIndex, OutStaticMeshVertices);
			};

			TArray<FVector3f> CurVertices;
			if (GetStaticMeshVertices(TemplateStaticMesh, Template2MHHeadMeshIndex, NumHeadMeshVertices, CurVertices))
			{
				Result.Add(EHeadFitToTargetMeshes::Head, CurVertices);
			}
			else
			{
				return EImportErrorCode::InvalidHeadMesh;
			}

			if (UStaticMesh* TemplateLeftEyeStaticMesh = Cast<UStaticMesh>(InTemplateLeftEyeMesh))
			{
				if (GetStaticMeshVertices(TemplateLeftEyeStaticMesh, Template2MHEyeLeftIndex, NumEyeMeshVertices, CurVertices))
				{
					Result.Add(EHeadFitToTargetMeshes::LeftEye, CurVertices);
				}
				else
				{
					return EImportErrorCode::InvalidLeftEyeMesh;
				}
			}
			else if (InTemplateLeftEyeMesh)
			{
				// A provided template that is not a static mesh used to be skipped silently, returning
				// Success with the part missing from the output.
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Left eye template mesh must be a static mesh when the head template is a static mesh"));
				return EImportErrorCode::InvalidLeftEyeMesh;
			}

			if (UStaticMesh* TemplateRightEyeStaticMesh = Cast<UStaticMesh>(InTemplateRightEyeMesh))
			{
				if (GetStaticMeshVertices(TemplateRightEyeStaticMesh, Template2MHEyeRightIndex, NumEyeMeshVertices, CurVertices))
				{
					Result.Add(EHeadFitToTargetMeshes::RightEye, CurVertices);
				}
				else
				{
					return EImportErrorCode::InvalidRightEyeMesh;
				}
			}
			else if (InTemplateRightEyeMesh)
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Right eye template mesh must be a static mesh when the head template is a static mesh"));
				return EImportErrorCode::InvalidRightEyeMesh;
			}

			if (UStaticMesh* TeethStaticMesh = Cast<UStaticMesh>(InTemplateTeethMesh))
			{
				if (GetStaticMeshVertices(TeethStaticMesh, Template2MHTeethIndex, NumTeethMeshVertices, CurVertices))
				{
					Result.Add(EHeadFitToTargetMeshes::Teeth, CurVertices);
				}
				else
				{
					return EImportErrorCode::InvalidTeethMesh;
				}
			}
			else if (InTemplateTeethMesh)
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Teeth template mesh must be a static mesh when the head template is a static mesh"));
				return EImportErrorCode::InvalidTeethMesh;
			}
		}
		else
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to get data for conforming as Template Mesh is invalid"));
			return EImportErrorCode::InvalidInputData;
		}

		OutVertices = MoveTemp(Result);
#endif
		return EImportErrorCode::Success;
	}

	EImportErrorCode GetMeshForBodyConformingFromMeshes(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector3f>& OutVertices)
	{
		OutVertices.Empty();
#if WITH_EDITOR
		if (!IsValid(InBodyTemplateMesh))
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Metahuman character or body template not provided."));
			return EImportErrorCode::GeneralError;
		}
		TSharedPtr<IDNAReader> BodyDnaReader = InIdentityModels.BodyArchetypeDna;         
		TSharedPtr<IDNAReader> CombinedDnaReader = InIdentityModels.CombinedArchetypeDna; 
		TSharedPtr<IDNAReader> HeadDnaReader = InIdentityModels.FaceArchetypeDna;         
		if (!BodyDnaReader || !CombinedDnaReader)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to get archetype DNA reader"));
			return EImportErrorCode::GeneralError;
		}
		// The head branches below feed this reader into map building / UV matching unguarded, so reject a
		// head template up front when the face archetype is missing.
		if (InHeadTemplateMesh && !HeadDnaReader)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Face archetype DNA reader missing from identity models"));
			return EImportErrorCode::GeneralError;
		}
		const int32 Template2MHLODIndex = 0;
		const int32 DNAArchetypeMeshIndex = 0;
		const int32 NumHeadMeshVertices = HeadDnaReader ? (int32)HeadDnaReader->GetVertexPositionCount(0) : 0;
		const int32 NumBodyMeshVertices = BodyDnaReader->GetVertexPositionCount(0);
		const int32 NumCombinedBodyMeshVertices = CombinedDnaReader->GetVertexPositionCount(0);

		// Scatters the body vertices (already in OutVertices) through the body-to-combined mapping into a
		// combined-sized array whose head-count prefix is InHeadVertices. The tail the mapping does not
		// cover is ZEROED, not left uninitialized (an uncovered index then yields a deterministic,
		// debuggable origin vertex -- same reasoning as the StateOps DNA sibling), and every index is
		// range-checked: an out-of-range mapping entry was a heap overwrite, and a combined-sized body
		// template paired with a head template used to scatter silently-wrong geometry (the mapping is
		// body-count sized).
		auto ScatterBodyIntoCombined = [&InIdentityModels, &OutVertices](TArray<FVector3f>&& InHeadVertices) -> bool
		{
			const TArray<int32> Mapping = StateOps::GetBodyToCombinedMapping(InIdentityModels);
			if (Mapping.Num() != OutVertices.Num())
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Body-to-combined mapping size (%d) does not match the body vertex count (%d); cannot combine with a head template."), Mapping.Num(), OutVertices.Num());
				return false;
			}

			TArray<FVector3f> CombinedVertices = MoveTemp(InHeadVertices);
			// Resize against the body model's own combined LOD0 count (the same source the mapping is built
			// against, and the DNA-based sibling GetMeshForBodyConformingFromDna uses) -- the combined
			// archetype DNA reader's raw vertex count is NOT guaranteed to agree with it.
			CombinedVertices.SetNumZeroed(StateOps::GetNumBodyLOD0MeshVertices(InIdentityModels, /*bInCombined*/ true));
			for (int32 VertexIndex = 0; VertexIndex < Mapping.Num(); ++VertexIndex)
			{
				if (!CombinedVertices.IsValidIndex(Mapping[VertexIndex]))
				{
					UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Body-to-combined mapping entry %d (%d) is outside the combined vertex range (%d)."), VertexIndex, Mapping[VertexIndex], CombinedVertices.Num());
					return false;
				}
				CombinedVertices[Mapping[VertexIndex]] = OutVertices[VertexIndex];
			}
			OutVertices = MoveTemp(CombinedVertices);
			return true;
		};

		if (USkeletalMesh* TemplateSkeletalMesh = Cast<USkeletalMesh>(InBodyTemplateMesh))
		{
			// Owned locally: CreateMapForUpdatingNeutralMesh heap-allocates and the map is only needed for
			// this extraction (it used to leak on every call).
			if (const TUniquePtr<FDNAToSkelMeshMap> DNAToSkelMeshMap{ USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(BodyDnaReader.Get(), TemplateSkeletalMesh) })
			{
				if (bInMatchVerticesByUVs)
				{
					if (!FMetaHumanSkeletalMeshUtils::GetUVCorrespondingSkeletalMeshVertices(TemplateSkeletalMesh, Template2MHLODIndex, DNAToSkelMeshMap.Get(), BodyDnaReader, DNAArchetypeMeshIndex, OutVertices))
					{
						OutVertices.Empty();
						return EImportErrorCode::InvalidInputData;
					}
				}
				else
				{
					if (!FMetaHumanSkeletalMeshUtils::GetSkeletalMeshVertices(TemplateSkeletalMesh, Template2MHLODIndex, DNAToSkelMeshMap.Get(), DNAArchetypeMeshIndex, OutVertices))
					{
						OutVertices.Empty();
						return EImportErrorCode::InvalidInputData;
					}
				}
			}
			else
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to create DNA to skel mesh map"));
				return EImportErrorCode::GeneralError;
			}
		}
		else if (UStaticMesh* TemplateStaticMesh = Cast<UStaticMesh>(InBodyTemplateMesh))
		{
			TArray<FVector3f> CurVertices;
			if (bInMatchVerticesByUVs)
			{
				if (FMetaHumanSkeletalMeshUtils::GetUVCorrespondingStaticMeshVertices(TemplateStaticMesh, Template2MHLODIndex, BodyDnaReader, DNAArchetypeMeshIndex, CurVertices))
				{
					OutVertices = CurVertices;
				}
				else
				{
					return EImportErrorCode::InvalidInputData;
				}
			}
			else
			{
				int32 NumMeshVertices = GetNumberOfVertices(TemplateStaticMesh, Template2MHLODIndex);
				if (NumMeshVertices != NumBodyMeshVertices && NumMeshVertices != NumCombinedBodyMeshVertices)
				{
					return EImportErrorCode::InvalidInputData;
				}

				if (FMetaHumanSkeletalMeshUtils::GetStaticMeshVertices(TemplateStaticMesh, Template2MHLODIndex, CurVertices))
				{
					OutVertices = CurVertices;
				}
				else
				{
					return EImportErrorCode::InvalidInputData;
				}
			}
		}
		else
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to get data for conforming as Template Mesh is invalid"));
			return EImportErrorCode::InvalidInputData;
		}

		if (USkeletalMesh* TemplateSkeletalMesh = Cast<USkeletalMesh>(InHeadTemplateMesh))
		{
			// Owned locally, same reasoning as the body map above.
			if (const TUniquePtr<FDNAToSkelMeshMap> DNAToSkelMeshMap{ USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(HeadDnaReader.Get(), TemplateSkeletalMesh) })
			{
				TArray<FVector3f> CurVertices;
				if (bInMatchVerticesByUVs)
				{
					if (!FMetaHumanSkeletalMeshUtils::GetUVCorrespondingSkeletalMeshVertices(TemplateSkeletalMesh, Template2MHLODIndex, DNAToSkelMeshMap.Get(), HeadDnaReader, 0, CurVertices))
					{
						OutVertices.Empty();
						return EImportErrorCode::InvalidInputData;
					}
				}
				else
				{
					if (!FMetaHumanSkeletalMeshUtils::GetSkeletalMeshVertices(TemplateSkeletalMesh, Template2MHLODIndex, DNAToSkelMeshMap.Get(), 0, CurVertices))
					{
						OutVertices.Empty();
						return EImportErrorCode::InvalidInputData;
					}
				}

				// Combine head and body into one mesh; OutVertices already contains the body.
				if (!ScatterBodyIntoCombined(MoveTemp(CurVertices)))
				{
					OutVertices.Empty();
					return EImportErrorCode::InvalidInputData;
				}
			}
			else
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to create DNA to skel mesh map"));
				OutVertices.Empty();
				return EImportErrorCode::GeneralError;
			}
		}
		else if (UStaticMesh* TemplateStaticMesh = Cast<UStaticMesh>(InHeadTemplateMesh))
		{
			TArray<FVector3f> CurVertices;
			if (bInMatchVerticesByUVs)
			{
				if (!FMetaHumanSkeletalMeshUtils::GetUVCorrespondingStaticMeshVertices(TemplateStaticMesh, Template2MHLODIndex, HeadDnaReader, DNAArchetypeMeshIndex, CurVertices))
				{
					OutVertices.Empty();
					return EImportErrorCode::InvalidInputData;
				}
			}
			else
			{
				int32 NumMeshVertices = GetNumberOfVertices(TemplateStaticMesh, Template2MHLODIndex);
				if (NumMeshVertices != NumHeadMeshVertices)
				{
					OutVertices.Empty();
					return EImportErrorCode::InvalidInputData;
				}

				if (!FMetaHumanSkeletalMeshUtils::GetStaticMeshVertices(TemplateStaticMesh, Template2MHLODIndex, CurVertices))
				{
					OutVertices.Empty();
					return EImportErrorCode::InvalidInputData;
				}
			}

			if (!ScatterBodyIntoCombined(MoveTemp(CurVertices)))
			{
				OutVertices.Empty();
				return EImportErrorCode::InvalidInputData;
			}
		}
#endif
		return EImportErrorCode::Success;
	}

	EImportErrorCode GetJointsForBodyConformingFromMesh(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
	{
		OutJointRotations.Empty();
		OutJointWorldTranslations.Empty();
#if WITH_EDITOR
		if (!IsValid(InSkelMesh))
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Input body skeletal mesh template not provided."));
			return EImportErrorCode::GeneralError;
		}
		TArray<int32> RLJointToUEBoneIndices;
		TSharedPtr<IDNAReader> ArchetypeDnaReader = InIdentityModels.BodyArchetypeDna;   
		if (!ArchetypeDnaReader)
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Body archetype DNA reader missing from identity models"));
			return EImportErrorCode::GeneralError;
		}
		MapJoints(InSkelMesh, ArchetypeDnaReader.Get(), RLJointToUEBoneIndices);
		TArray<FVector3f> TemplateMeshComponentJointTranslations = FMetaHumanSkeletalMeshUtils::GetComponentSpaceJointTranslations(InSkelMesh);
		const TArray<FTransform>& RawBonePose = InSkelMesh->GetRefSkeleton().GetRawRefBonePose();

		const int32 NumJoints = ArchetypeDnaReader->GetJointCount();
		// Both output arrays are sized by the joint count. Sizing rotations by the bone count would hand the
		// caller a tail of uninitialized entries past the joint count).
		OutJointRotations.SetNumUninitialized(NumJoints);
		OutJointWorldTranslations.SetNumUninitialized(NumJoints);
		for (int32 JointIndex = 0; JointIndex < NumJoints; JointIndex++)
		{
			const int32 BoneIndex = RLJointToUEBoneIndices[JointIndex];
			if (BoneIndex == INDEX_NONE)
			{
				FString BoneName = ArchetypeDnaReader->GetJointName(static_cast<uint16>(JointIndex));
				UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Selected skel mesh must be consistent with MetaHuman topology. Bone: %s not found in template mesh."), *BoneName);
				// Empty both arrays on every non-Success return so callers never receive partially written results.
				OutJointRotations.Empty();
				OutJointWorldTranslations.Empty();
				return EImportErrorCode::InvalidInputBones;
			}
			OutJointWorldTranslations[JointIndex] = TemplateMeshComponentJointTranslations[BoneIndex];
			FVector Euler = FVector::DegreesToRadians(RawBonePose[BoneIndex].GetRotation().Rotator().Euler());
			OutJointRotations[JointIndex].X = Euler.X;
			OutJointRotations[JointIndex].Y = Euler.Y;
			OutJointRotations[JointIndex].Z = Euler.Z;
		}
#endif
		return EImportErrorCode::Success;
	}
}
