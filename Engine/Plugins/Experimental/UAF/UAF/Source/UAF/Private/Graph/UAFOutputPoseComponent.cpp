// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/UAFOutputPoseComponent.h"

#include "AnimationRuntime.h"
#include "ReferencePose.h"
#include "Engine/SkeletalMesh.h"
#include "Graph/AnimNext_LODPose.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/ModuleEvents.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

void FUAFOutputPoseComponent::CalcBoundsFromPhysicsAsset(const UPhysicsAsset* InPhysicAsset, TConstArrayView<FTransform> InComponentTransforms, const FTransform& InLocalToWorld, FBox& OutWorldBounds, FBox& OutLocalBounds) const
{
	OutLocalBounds = FBox(ForceInit);
	OutWorldBounds = FBox(ForceInit);

	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	TConstArrayView<int32> BodyIndexRefs = InPhysicAsset->BoundsBodies;
	TConstArrayView<TObjectPtr<USkeletalBodySetup>> SkeletalBodySetups = InPhysicAsset->SkeletalBodySetups;

	// Then iterate over bodies we want to consider, calculating bounding box for each
	const int32 BodySetupNum = BodyIndexRefs.Num();
	for(int32 BodySetupIndex = 0; BodySetupIndex < BodySetupNum; ++BodySetupIndex)
	{
		const int32 BodyIndex = BodyIndexRefs[BodySetupIndex];
		const UBodySetup* BodySetup = SkeletalBodySetups[BodyIndex];

		if (BodySetupIndex + 1 < BodySetupNum)
		{
			int32 NextIndex = BodyIndexRefs[BodySetupIndex + 1];
			FPlatformMisc::Prefetch(SkeletalBodySetups[NextIndex]);
			FPlatformMisc::Prefetch(SkeletalBodySetups[NextIndex], PLATFORM_CACHE_LINE_SIZE);
		}

		const int32 BoneIndex = RefSkeleton.FindBoneIndex(BodySetup->BoneName);
		if(BoneIndex != INDEX_NONE)
		{
			FBox BodySetupLocalBounds = BodySetup->AggGeom.CalcAABB(InComponentTransforms[BoneIndex]);

			const FTransform WorldBoneTransform = InComponentTransforms[BoneIndex] * InLocalToWorld;
			FBox BodySetupWorldBounds = BodySetup->AggGeom.CalcAABB(WorldBoneTransform);

			auto SanitizeScaledBounds = [](FBox& InBounds)
			{
				if (InBounds.Min.X > InBounds.Max.X)
				{
					Swap(InBounds.Min.X, InBounds.Max.X);
				}

				if (InBounds.Min.Y > InBounds.Max.Y)
				{
					Swap(InBounds.Min.Y, InBounds.Max.Y);
				}

				if (InBounds.Min.Z > InBounds.Max.Z)
				{
					Swap(InBounds.Min.Z, InBounds.Max.Z);
				}
			};

			SanitizeScaledBounds(BodySetupLocalBounds);
			SanitizeScaledBounds(BodySetupWorldBounds);

			OutLocalBounds += BodySetupLocalBounds;
			OutWorldBounds += BodySetupWorldBounds;
		}
	}

	auto SanitizeZeroBounds = [&InLocalToWorld](FBox& InBox)
	{
		if(!InBox.IsValid)
		{
			InBox = FBox(InLocalToWorld.GetLocation(), InLocalToWorld.GetLocation());
		}

		const float MinBoundSize = 1.f;
		const FVector BoxSize = InBox.GetSize();

		if(BoxSize.GetMin() < MinBoundSize)
		{
			const FVector ExpandByDelta ( FMath::Max<FVector::FReal>(0, MinBoundSize - BoxSize.X), FMath::Max<FVector::FReal>(0, MinBoundSize - BoxSize.Y), FMath::Max<FVector::FReal>(0, MinBoundSize - BoxSize.Z) );
			InBox = InBox.ExpandBy(ExpandByDelta * 0.5f);	//expand by applies to both directions with GetSize applies to total size so divide by 2
		}
	};

	SanitizeZeroBounds(OutLocalBounds);
	SanitizeZeroBounds(OutWorldBounds);
}

void FUAFOutputPoseComponent::CalcMeshBound(TConstArrayView<FTransform> InComponentTransforms, const FTransform& InLocalToWorld, FBoxSphereBounds& OutWorldBounds, FBoxSphereBounds& OutLocalBounds) const
{
	const FVector DrawScale = InLocalToWorld.GetScale3D();
	const UPhysicsAsset* PhysicsAsset = Mesh->GetPhysicsAsset();

	// Can only use the PhysicsAsset to calculate the bounding box if we are not non-uniformly scaling the mesh.
	if(DrawScale.IsUniform() && PhysicsAsset != nullptr && PhysicsAsset->SkeletalBodySetups.Num())
	{
		FBox WorldBox;
		FBox LocalBox;
		CalcBoundsFromPhysicsAsset(PhysicsAsset, InComponentTransforms, InLocalToWorld, WorldBox, LocalBox);
		OutLocalBounds = FBoxSphereBounds(LocalBox);
		OutWorldBounds = FBoxSphereBounds(WorldBox);
	}
	// Fallback is to use the one from the skeletal mesh.
	// Usually pretty bad in terms of accuracy of where the SkelMesh Bounds are located (i.e. usually bigger than it needs to be)
	else
	{
		OutLocalBounds = Mesh->GetBounds();
		OutWorldBounds = OutLocalBounds.TransformBy(InLocalToWorld);
	}
}

void FUAFOutputPoseComponent::WritePose(const FAnimNextGraphLODPose& InPose)
{
	SerialNumber++;

	// If serial number wrapped, skip zero so client serials that have just been created will always mismatch
	if (SerialNumber == 0)
	{
		SerialNumber++;
	}

	Pose = InPose;

	if (SignalFunction.IsSet())
	{
		// Signal on the GT that the pose was written
		GetModuleInstance().QueueOutputTraitEvent(
			MakeTraitEvent<FAnimNextModule_ActionEvent>([Function = SignalFunction]()
			{
				Function();
			})
		);
	}
}

bool FUAFOutputPoseComponent::GenerateMeshRenderData(
	uint32 InSerialNumber,
	int32 InMeshLOD,
	const FTransform& InLocalToWorld,
	TFunctionRef<void(TConstArrayView<FMatrix44f> InReferenceToLocalMatrices, const FBoxSphereBounds& InWorldBounds, const FBoxSphereBounds& InLocalBounds, uint32 InSerialNumber)> InFunction) const
{
	// Zero serial indicates no valid pose to output, so early out
	if (SerialNumber == 0)
	{
		return false;
	}

	// Always call the read function when the supplied serial is zero, otherwise only call it on mismatched serial numbers
	if (InSerialNumber != 0 && InSerialNumber == SerialNumber)
	{
		return false;
	}

	if (!ensure(Mesh != nullptr))
	{
		return false;
	}

	FMemMark MemMark(FMemStack::Get());

	// Build render matrices from pose
	const UE::UAF::FReferencePose& ReferencePose = Pose.LODPose.GetRefPose();
	const TArray<FMatrix44f>& RefBasesInvMatrix = Mesh->GetRefBasesInvMatrix();

	const TArrayView<const FBoneIndexType> MeshBoneIndexToParentMeshBoneIndexMap = ReferencePose.GetMeshBoneIndexToParentMeshBoneIndexMap();
	const TArrayView<const FBoneIndexType> LODBoneIndexToMeshBoneIndexMap = ReferencePose.GetLODBoneIndexToMeshBoneIndexMap(Pose.LODPose.LODLevel);

	checkf(LODBoneIndexToMeshBoneIndexMap.Num() == Pose.LODPose.GetNumBones(), TEXT("Buffer mismatch: %d:%d"), LODBoneIndexToMeshBoneIndexMap.Num(), Pose.LODPose.GetNumBones());

	TArray<FTransform, TMemStackAllocator<>> ComponentSpacePose;
	TArray<FMatrix44f, TMemStackAllocator<>> ReferenceToLocalMatrices;
	ComponentSpacePose.SetNumUninitialized(MeshBoneIndexToParentMeshBoneIndexMap.Num());
	ReferenceToLocalMatrices.SetNumUninitialized(MeshBoneIndexToParentMeshBoneIndexMap.Num());

	const int32 NumPoseLODBones = Pose.LODPose.GetNumBones();
	const FBoneIndexType* RESTRICT MeshBoneIndexToParentMeshBoneIndexMapPtr = MeshBoneIndexToParentMeshBoneIndexMap.GetData();
	const FBoneIndexType* RESTRICT LODBoneIndexToMeshBoneIndexMapPtr = LODBoneIndexToMeshBoneIndexMap.GetData();
	FTransform* RESTRICT ComponentSpaceData = ComponentSpacePose.GetData();

	// First bone (if we have one) is always root bone, and it doesn't have a parent.
	{
		check(LODBoneIndexToMeshBoneIndexMap[0] == 0);
		ComponentSpacePose[0] = Pose.LODPose.LocalTransformsView[0];
		checkSlow(ComponentSpacePose[0].IsRotationNormalized());
		checkSlow(!ComponentSpacePose[0].ContainsNaN());
		const FMatrix44f ReferenceToLocal = (FMatrix44f)ComponentSpacePose[0].ToMatrixWithScale();
		VectorMatrixMultiply(&ReferenceToLocalMatrices[0], &RefBasesInvMatrix[0], &ReferenceToLocal);
	}

	for (int32 LODBoneIndex = 1; LODBoneIndex < NumPoseLODBones; ++LODBoneIndex)
	{
		const FTransform LocalSpaceTransform = Pose.LODPose.LocalTransformsView[LODBoneIndex];

		const FBoneIndexType MeshBoneIndex = LODBoneIndexToMeshBoneIndexMapPtr[LODBoneIndex];
		const FBoneIndexType ParentMeshBoneIndex = MeshBoneIndexToParentMeshBoneIndexMapPtr[MeshBoneIndex];

		const FTransform* RESTRICT ParentComponentSpaceTransform = ComponentSpaceData + ParentMeshBoneIndex;

		FTransform* RESTRICT ComponentSpaceTransform = ComponentSpaceData + MeshBoneIndex;

		FTransform::Multiply(ComponentSpaceTransform, &LocalSpaceTransform, ParentComponentSpaceTransform);

		ComponentSpaceTransform->NormalizeRotation();

		checkSlow(ComponentSpaceTransform->IsRotationNormalized());
		checkSlow(!ComponentSpaceTransform->ContainsNaN());

		const FMatrix44f ReferenceToLocal = (FMatrix44f)ComponentSpaceTransform->ToMatrixWithScale();
		VectorMatrixMultiply(&ReferenceToLocalMatrices[MeshBoneIndex], &RefBasesInvMatrix[MeshBoneIndex], &ReferenceToLocal);
	}

	if (InMeshLOD < Pose.LODPose.LODLevel)
	{
		// If we evaluate the animation with lower quality than the visual mesh, we might
		// have some transforms that we didn't compute. We'll grab the reference pose for them.
		const TArrayView<const FBoneIndexType> LODBoneIndexToMeshBoneIndexMapForMeshLOD = ReferencePose.GetLODBoneIndexToMeshBoneIndexMap(InMeshLOD);

		const int32 NumMeshLODBones = LODBoneIndexToMeshBoneIndexMapForMeshLOD.Num();
		check(NumPoseLODBones <= NumMeshLODBones);

		const FBoneIndexType* RESTRICT LODBoneIndexToMeshBoneIndexMapForMeshLODPtr = LODBoneIndexToMeshBoneIndexMapForMeshLOD.GetData();

		for (int32 LODBoneIndex = NumPoseLODBones; LODBoneIndex < NumMeshLODBones; ++LODBoneIndex)
		{
			const FTransform LocalSpaceTransform = ReferencePose.GetRefPoseTransform(LODBoneIndex);

			const FBoneIndexType MeshBoneIndex = LODBoneIndexToMeshBoneIndexMapForMeshLODPtr[LODBoneIndex];
			const FBoneIndexType ParentMeshBoneIndex = MeshBoneIndexToParentMeshBoneIndexMapPtr[MeshBoneIndex];

			const FTransform* RESTRICT ParentComponentSpaceTransform = ComponentSpaceData + ParentMeshBoneIndex;

			FTransform* RESTRICT ComponentSpaceTransform = ComponentSpaceData + MeshBoneIndex;

			FTransform::Multiply(ComponentSpaceTransform, &LocalSpaceTransform, ParentComponentSpaceTransform);

			ComponentSpaceTransform->NormalizeRotation();

			checkSlow(ComponentSpaceTransform->IsRotationNormalized());
			checkSlow(!ComponentSpaceTransform->ContainsNaN());

			const FMatrix44f ReferenceToLocal = (FMatrix44f)ComponentSpaceTransform->ToMatrixWithScale();
			VectorMatrixMultiply(&ReferenceToLocalMatrices[MeshBoneIndex], &RefBasesInvMatrix[MeshBoneIndex], &ReferenceToLocal);
		}
	}

	// Calc bounds
	FBoxSphereBounds WorldBounds(ForceInit);
	FBoxSphereBounds LocalBounds(ForceInit);
	CalcMeshBound(ComponentSpacePose, InLocalToWorld, WorldBounds, LocalBounds);
	InFunction(ReferenceToLocalMatrices, WorldBounds, LocalBounds, SerialNumber);
	return true;
}

void FUAFOutputPoseComponent::BindToHost(USkeletalMesh* InMesh, TFunction<void(void)>&& InSignalFunction)
{
	check(InMesh);
	Mesh = InMesh;
	SignalFunction = MoveTemp(InSignalFunction);
	RefPose.ReferencePose = UE::UAF::FDataRegistry::Get()->GetOrGenerateReferencePose(Mesh);
}