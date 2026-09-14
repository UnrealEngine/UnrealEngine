// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"

#include "MetaHumanTechEditToolsLog.h"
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
	void ReproduceFaceMesh(
		USkeletalMesh* InFaceMesh, 
		TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, 
		const FFaceState& InFaceState, 
		const FMetaHumanRigEvaluatedState& InVerticesAndNormals, 
		ELodUpdateOption InUpdateOption, 
		USkeletalMesh* InPreviewMergedHeadAndBody, 
		const FMergedMeshMapping* InPreviewMergedMeshMapping)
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

		// The tool broadcasts after the mesh update completes.
	}

	// Update body ref-pose joints from state values so groom physics can track them, then restore the body.
	// Only the head keeps the joint update needed for grooms. The mapping uses IDNAReader.
	// State values update groom physics, then the body is restored. The head needs the temporary joint update.
	void UpdateBodyMeshNeutralJointsFromState(USkeletalMesh* InBodyMesh, const FBodyState& InBodyState, TSharedRef<IDNAReader> InArchetypeBodyDna)
	{
		USkeletalMesh* InSkelMesh = InBodyMesh;
		TArray<int32> RLJointToUEBoneIndices;
		MapJoints(InSkelMesh, &InArchetypeBodyDna.Get(), RLJointToUEBoneIndices);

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
				UE_LOGF(LogMetaHumanTechEditTools, Warning, "Body state reports %d joints but the mesh DNA maps only %d; the extra joints are ignored.",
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

				if (InArchetypeBodyDna->GetJointParentIndex(DnaJointIndex) == DnaJointIndex) // highest joint of the DNA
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
	void ReproduceBodyMesh(
		USkeletalMesh* InBodyMesh, 
		TSharedRef<FDNAToSkelMeshMap> InBodyDnaMap, 
		const FBodyState& InBodyState, 
		const FMetaHumanRigEvaluatedState& InVerticesAndNormals, 
		ELodUpdateOption InUpdateOption, 
		bool bInUpdateDnaState, 
		USkeletalMesh* InPreviewMergedHeadAndBody, 
		const FMergedMeshMapping* InPreviewMergedMeshMapping,
		TSharedRef<IDNAReader> InArchetypeBodyDna)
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
			// StateToDna copies archetype data into a new reader without modifying the shared archetype.
			// Alias attaches the new state DNA to the mesh, not the archetype reader.
			{
				TSharedRef<IDNAReader> StateDnaReader = InBodyState.StateToDna(InArchetypeBodyDna->Unwrap());

				const FMetaHumanSkeletalMeshUtils::EUpdateFlags UpdateFlags =
					FMetaHumanSkeletalMeshUtils::EUpdateFlags::Joints |
					FMetaHumanSkeletalMeshUtils::EUpdateFlags::SkinWeights |
					FMetaHumanSkeletalMeshUtils::EUpdateFlags::DNA;

				TSharedRef<FDNAToSkelMeshMap> BodyDnaMapRef = InBodyDnaMap;
				FMetaHumanSkeletalMeshUtils::UpdateSkelMeshFromDNA(
					StateDnaReader,
					UpdateFlags,
					BodyDnaMapRef,
					EMetaHumanCharacterOrientation::Y_UP,
					InBodyMesh);
				// UpdateSkelMeshFromDNA can replace map internals during mesh mutation; preserve that rebuilt mapping for subsequent updates.
				*InBodyDnaMap = *BodyDnaMapRef;
			}
		}
		else
		{
			UpdateBodyMeshNeutralJointsFromState(InBodyMesh, InBodyState, InArchetypeBodyDna);
		}
	}

	void UpdateBindPose(const FFaceBindPoseSource& InSource, USkeletalMesh* InTargetFaceMesh)
	{
		if (InSource.bUseJointTransforms)
		{
			if (InSource.JointTranslations.Num() > 0 && InSource.ArchetypeBodyDna.IsValid())
			{
				FMetaHumanSkeletalMeshUtils::UpdateBindPoseFromJointTransforms(
					InSource.JointTranslations, InSource.JointRotations, InSource.ArchetypeBodyDna.ToSharedRef(), InTargetFaceMesh);
			}
		}
		else if (InSource.CombinedOrBodyMesh)
		{
			if (InSource.ArchetypeBodyDna.IsValid())
			{
				// Copy only joints named by the filter DNA; leave other head/facial bones to face updates.
				
				TSet<FName> BodyJointNames;
				const int32 JointCount = InSource.ArchetypeBodyDna->GetJointCount();
				BodyJointNames.Reserve(JointCount);
				for (int32 JointIndex = 0; JointIndex < JointCount; ++JointIndex)
				{
					BodyJointNames.Add(FName(*InSource.ArchetypeBodyDna->GetJointName(JointIndex)));
				}
				FMetaHumanSkeletalMeshUtils::UpdateBindPoseFromSource(InSource.CombinedOrBodyMesh, InTargetFaceMesh, &BodyJointNames);
			}
			else
			{
				// Without filter DNA, copy all matching bones; a source with facial bones can overwrite the face's pose.
				FMetaHumanSkeletalMeshUtils::UpdateBindPoseFromSource(InSource.CombinedOrBodyMesh, InTargetFaceMesh);
			}
		}
		// else: empty source (no body model and no fixed body) - the uniform no-op.
	}

	// Updates the mesh from installed face state without broadcasting; preview updates need a mesh and valid mapping.
	void ReproduceFaceAfterBody(
		USkeletalMesh* InFaceMesh, 
		const FFaceBindPoseSource& InBindPoseSource, 
		TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, 
		const FFaceState& InInstalledFaceState, 
		const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, 
		ELodUpdateOption InUpdateOption, 
		bool bInUpdateNeutral, 
		USkeletalMesh* InPreviewMergedHeadAndBody, 
		const FMergedMeshMapping* InPreviewMergedMeshMapping)
	{
		ReproduceFaceMesh(InFaceMesh, InFaceDnaMap, InInstalledFaceState, InFaceVerticesAndNormals, InUpdateOption, InPreviewMergedHeadAndBody, InPreviewMergedMeshMapping);

		if (bInUpdateNeutral)
		{
			UpdateBindPose(InBindPoseSource, InFaceMesh);
		}
	}

	// ------------------------------------------------------------------------
	// Neck adaptation
	// ------------------------------------------------------------------------
	FNeckAdaptInputs SnapshotNeckAdaptInputs(USkeletalMesh* InCombinedHeadBodyMesh, TSharedRef<IDNAReader> InCombinedArchetypeDna)
	{
		FNeckAdaptInputs Result;

		check(InCombinedHeadBodyMesh);

		// A merged mesh may lack a LOD0 description. Return empty inputs instead of reading null.
		
		FMeshDescription* MeshDescription = InCombinedHeadBodyMesh->GetMeshDescription(0);
		if (!MeshDescription)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Warning, "Unable to snapshot neck-adapt inputs: combined mesh '%ls' has no LOD0 mesh description.", *InCombinedHeadBodyMesh->GetName());
			return Result;
		}

		TArray<FTransform> RawBonePose = InCombinedHeadBodyMesh->GetRefSkeleton().GetRawRefBonePose();

		// TSharedRef::Get returns a reference; the mapping APIs need its address.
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
		// Use copied mesh inputs so adaptation changes only the new face state.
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
		// Check every joint of a compatible body DNA resolves by name in the target body SKM
		{
			const FReferenceSkeleton& RefSkeleton = InBodyMesh->GetRefSkeleton();
			const uint16 JointCount = InBodyDNAReader->GetJointCount();
			uint16 ResolvedJointCount = 0;
			for (uint16 JointIndex = 0; JointIndex < JointCount; ++JointIndex)
			{
				if (RefSkeleton.FindBoneIndex(FName(*InBodyDNAReader->GetJointName(JointIndex))) != INDEX_NONE)
				{
					++ResolvedJointCount;
				}
			}
			if (ResolvedJointCount != JointCount)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"Joint count mismatch: %d DNA joints but only %d resolve in '%ls'; rejecting the in-place body update.",
					JointCount, ResolvedJointCount, *InBodyMesh->GetName());
				return false;
			}
		}

		// Check the DNA map size is in range of the DNA reader  
		{
			const int32 MappedLodCount = InBodyDnaMap->ImportDNAVtxToUEVtxIndex.Num();
			if (InBodyDNAReader->GetLODCount() != MappedLodCount)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"DNA LOD count mismatch: %d vs mapped %d; rejecting the in-place body update.",
					InBodyDNAReader->GetLODCount(), MappedLodCount);
				return false;
			}
			for (int32 LodIndex = 0; LodIndex < MappedLodCount; ++LodIndex)
			{
				const TArray<TArray<int32>>& MappedMeshes = InBodyDnaMap->ImportDNAVtxToUEVtxIndex[LodIndex];
				if (InBodyDNAReader->GetMeshCount() != MappedMeshes.Num())
				{
					UE_LOGF(LogMetaHumanTechEditTools, Warning,
						"DNA mesh count mismatch: %d vs mapped %d; rejecting the in-place body update.",
						InBodyDNAReader->GetMeshCount(), MappedMeshes.Num());
					return false;
				}
				for (int32 MeshIndex = 0; MeshIndex < MappedMeshes.Num(); ++MeshIndex)
				{
					if (!MappedMeshes[MeshIndex].IsEmpty()
						&& static_cast<int32>(InBodyDNAReader->GetVertexPositionCount(static_cast<uint16>(MeshIndex))) != MappedMeshes[MeshIndex].Num())
					{
						UE_LOGF(LogMetaHumanTechEditTools, Warning,
							"DNA vertex count mismatch on mesh %d: %u vs mapped %d; rejecting the in-place body update.",
							MeshIndex, InBodyDNAReader->GetVertexPositionCount(static_cast<uint16>(MeshIndex)), MappedMeshes[MeshIndex].Num());
						return false;
					}
				}
			}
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
	bool UpdateMeshesFromConformIteration(
		USkeletalMesh* InFaceMesh, 
		USkeletalMesh* InBodyMesh, 
		TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, 
		TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, 
		const FFaceState& InFaceState, 
		const FBodyState& InBodyState, 
		const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, 
		const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, 
		const TArray<FVector3f>& InJointPositions, 
		const TArray<FRotator3f>& InJointRotations, 
		TSharedRef<IDNAReader> InArchetypeBodyDna, 
		TArray<FTransform>& OutDebugBoneTransforms)
	{
		// Reset on entry so a caller reading the out-array after a false return finds it empty. Both body and face reproduction below use LOD0Only regardless of other reproduction options,
		OutDebugBoneTransforms.Reset();

		TArray<FTransform> JointComponentTransforms = FMetaHumanSkeletalMeshUtils::GetUECoordinateComponentTransforms(
			InBodyMesh,
			InArchetypeBodyDna,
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

	void GetDebugBoneTransforms(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FBodyState& InBodyState, TSharedRef<IDNAReader> InArchetypeBodyDna, TArray<FTransform>& OutDebugBoneTransforms)
	{
		// Reset on entry so the skip path below does not hand back stale caller data.
		OutDebugBoneTransforms.Reset();

		{
			// Refresh the joint mapping explicitly because the shared map is mutable here.
			InBodyDnaMap->MapJoints(&InArchetypeBodyDna.Get());

			TArray<FVector3f> JointTranslations;
			TArray<FRotator3f> JointRotations;
			InBodyState.GetNeutralJointTransforms(InBodyState.CopyComponentPose(), JointTranslations, JointRotations);
			OutDebugBoneTransforms = FMetaHumanSkeletalMeshUtils::GetUECoordinateComponentTransforms(
				InBodyMesh,
				InArchetypeBodyDna,
				JointTranslations,
				JointRotations,
				InBodyDnaMap.Get(),
				EMetaHumanCharacterOrientation::Y_UP);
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
				// Include body-volume edits in the same transaction as constraint updates.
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
				// Volumes fill sphyls before boxes. Subtract the sphyl count to start at the first box.
				else if (const int32 BoxIndex = PhysicsBodyIndex - BodySetup->AggGeom.SphylElems.Num(); BoxIndex < BodySetup->AggGeom.BoxElems.Num())
				{
					FKBoxElem& BoxElem = BodySetup->AggGeom.BoxElems[BoxIndex];
					// Change only position so the authored rotation is preserved.
					FTransform BodyTransform = BoxElem.GetTransform();
					BodyTransform.SetTranslation(PhysicsBodyVolumes[PhysicsBodyIndex].Center);
					BoxElem.SetTransform(BodyTransform);

					// Titan Extent and FKBoxElem both use full sizes, not half-extents.
					BoxElem.X = PhysicsBodyVolumes[PhysicsBodyIndex].Extent.X;
					BoxElem.Y = PhysicsBodyVolumes[PhysicsBodyIndex].Extent.Y;
					BoxElem.Z = PhysicsBodyVolumes[PhysicsBodyIndex].Extent.Z;
				}
				else
				{
					UE_LOGF(LogMetaHumanTechEditTools, Warning, "Physics volume %d for bone '%ls' has no sphyl/box element to receive it and was skipped.",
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
	EImportErrorCode GetDataForConforming(const FIdentityModels& InIdentityModels, const UMetaHumanSkeletalMeshEditTool::FConformTemplateMeshes& InTemplateMeshes, const UMetaHumanSkeletalMeshEditTool::FImportFromTemplateParams& InImportParams, TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& OutVertices)
	{
		// Publish results only on success so failures leave the output empty.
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
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to get archetype DNA reader");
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
			// Own the allocated map locally; it is needed only during extraction.
			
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
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to create DNA to skel mesh map");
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
				// Reject wrong template types instead of returning success with a missing part.
				
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Left eye template mesh must be a static mesh when the head template is a static mesh");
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
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Right eye template mesh must be a static mesh when the head template is a static mesh");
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
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Teeth template mesh must be a static mesh when the head template is a static mesh");
				return EImportErrorCode::InvalidTeethMesh;
			}
		}
		else
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to get data for conforming as Template Mesh is invalid");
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
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Metahuman character or body template not provided.");
			return EImportErrorCode::GeneralError;
		}
		TSharedPtr<IDNAReader> BodyDnaReader = InIdentityModels.BodyArchetypeDna;         
		TSharedPtr<IDNAReader> CombinedDnaReader = InIdentityModels.CombinedArchetypeDna; 
		TSharedPtr<IDNAReader> HeadDnaReader = InIdentityModels.FaceArchetypeDna;         
		if (!BodyDnaReader || !CombinedDnaReader)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to get archetype DNA reader");
			return EImportErrorCode::GeneralError;
		}
		// The head branches below feed this reader into map building / UV matching unguarded, so reject a
		// head template up front when the face archetype is missing.
		if (InHeadTemplateMesh && !HeadDnaReader)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Face archetype DNA reader missing from identity models");
			return EImportErrorCode::GeneralError;
		}
		const int32 Template2MHLODIndex = 0;
		const int32 DNAArchetypeMeshIndex = 0;
		const int32 NumHeadMeshVertices = HeadDnaReader ? (int32)HeadDnaReader->GetVertexPositionCount(0) : 0;
		const int32 NumBodyMeshVertices = BodyDnaReader->GetVertexPositionCount(0);
		const int32 NumCombinedBodyMeshVertices = CombinedDnaReader->GetVertexPositionCount(0);

		// Keep head vertices first and map OutVertices into the combined array; zero new entries for defined unmapped positions.
		// Check mapping size and indices before reading or writing.
		auto ScatterBodyIntoCombined = [&InIdentityModels, &OutVertices](TArray<FVector3f>&& InHeadVertices) -> bool
		{
			const TArray<int32> Mapping = StateOps::GetBodyToCombinedMapping(InIdentityModels);
			if (Mapping.Num() != OutVertices.Num())
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Body-to-combined mapping size (%d) does not match the body vertex count (%d); cannot combine with a head template.", Mapping.Num(), OutVertices.Num());
				return false;
			}

			TArray<FVector3f> CombinedVertices = MoveTemp(InHeadVertices);
			// Size from the body model to match its mapping; combined-archetype DNA may have a different count.
			CombinedVertices.SetNumZeroed(StateOps::GetNumBodyLOD0MeshVertices(InIdentityModels, /*bInCombined*/ true));
			for (int32 VertexIndex = 0; VertexIndex < Mapping.Num(); ++VertexIndex)
			{
				if (!CombinedVertices.IsValidIndex(Mapping[VertexIndex]))
				{
					UE_LOGF(LogMetaHumanTechEditTools, Error, "Body-to-combined mapping entry %d (%d) is outside the combined vertex range (%d).", VertexIndex, Mapping[VertexIndex], CombinedVertices.Num());
					return false;
				}
				CombinedVertices[Mapping[VertexIndex]] = OutVertices[VertexIndex];
			}
			OutVertices = MoveTemp(CombinedVertices);
			return true;
		};

		if (USkeletalMesh* TemplateSkeletalMesh = Cast<USkeletalMesh>(InBodyTemplateMesh))
		{
			// Own the allocated map locally; it is needed only during extraction.
			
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
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to create DNA to skel mesh map");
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
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to get data for conforming as Template Mesh is invalid");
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
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to create DNA to skel mesh map");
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
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Input body skeletal mesh template not provided.");
			return EImportErrorCode::GeneralError;
		}
		TArray<int32> RLJointToUEBoneIndices;
		TSharedPtr<IDNAReader> ArchetypeDnaReader = InIdentityModels.BodyArchetypeDna;   
		if (!ArchetypeDnaReader)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Body archetype DNA reader missing from identity models");
			return EImportErrorCode::GeneralError;
		}
		MapJoints(InSkelMesh, ArchetypeDnaReader.Get(), RLJointToUEBoneIndices);
		TArray<FVector3f> TemplateMeshComponentJointTranslations = FMetaHumanSkeletalMeshUtils::GetComponentSpaceJointTranslations(InSkelMesh);
		const TArray<FTransform>& RawBonePose = InSkelMesh->GetRefSkeleton().GetRawRefBonePose();

		const int32 NumJoints = ArchetypeDnaReader->GetJointCount();
		// Size both outputs by DNA joints, not skeleton bones, to avoid unwritten entries.
		OutJointRotations.SetNumUninitialized(NumJoints);
		OutJointWorldTranslations.SetNumUninitialized(NumJoints);
		for (int32 JointIndex = 0; JointIndex < NumJoints; JointIndex++)
		{
			const int32 BoneIndex = RLJointToUEBoneIndices[JointIndex];
			if (BoneIndex == INDEX_NONE)
			{
				FString BoneName = ArchetypeDnaReader->GetJointName(static_cast<uint16>(JointIndex));
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Selected skel mesh must be consistent with MetaHuman topology. Bone: %ls not found in template mesh.", *BoneName);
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
