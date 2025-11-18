// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNext_LODPose.h"
#include "Module/UAFModuleInstanceComponent.h"

#include "UAFOutputPoseComponent.generated.h"

#define UE_API UAF_API

struct FRigUnit_UAFWriteOutputPose;
class UMeshEntityComponentImpl_Skinned;
class FEntitySkeletalAnimationModule;
struct FUAFOutputPoseComponent;

// Module component used to identify output poses
USTRUCT()
struct FUAFOutputPoseComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	// Get the refpose for the mesh we are bound to
	const FAnimNextGraphReferencePose& GetRefPose() const
	{
		ensure(RefPose.ReferencePose.IsValid());
		return RefPose;
	}

private:
	// Write the pose
	// @param    InPose    The pose to write
	void WritePose(const FAnimNextGraphLODPose& InPose);

	// Generate the pose etc. for rendering by a mesh.
	// If the serial numbers differ, a read occurs, otherwise the read is skipped.
	// If the supplied serial number matches the one held in this component, then the pose is assumed to have not been written, so no copy needs to occur
	// If the serial number supplied is zero, then the read will always succeed
	// @param    InSerialNumber    The current serial number that the reader holds
	// @param    InMeshLOD         The pose LOD to generate
	// @param    InLocalToWorld    The local to world transform used to generate bounds
	// @param    InFunction        The function to call on read
	// @return true if the read was successful (i.e. the serial numbers were mismatched)
	UE_API bool GenerateMeshRenderData(uint32 InSerialNumber, int32 InMeshLOD, const FTransform& InLocalToWorld, TFunctionRef<void(TConstArrayView<FMatrix44f> InReferenceToLocalMatrices, const FBoxSphereBounds& InWorldBounds, const FBoxSphereBounds& InLocalBounds, uint32 InSerialNumber)> InReadFunction) const;

	// Helper function used to calculate animated mesh bounds.
	// Note: Adapted from USkinnedMeshComponent::CalcMeshBound
	void CalcMeshBound(TConstArrayView<FTransform> InComponentTransforms, const FTransform& InLocalToWorld, FBoxSphereBounds& OutWorldBounds, FBoxSphereBounds& OutLocalBounds) const;

	// Helper function used to calculate physics-asset defined bounds.
	// Note: Adapted from UPhysicsAsset::CalcAABB
	void CalcBoundsFromPhysicsAsset(const UPhysicsAsset* InPhysicAsset, TConstArrayView<FTransform> InComponentTransforms, const FTransform& InLocalToWorld, FBox& OutWorldBounds, FBox& OutLocalBounds) const;

	// Called to bind this component to a specific mesh host
	UE_API void BindToHost(USkeletalMesh* InMesh, TFunction<void(void)>&& InSignalFunction);

private:
	friend FRigUnit_UAFWriteOutputPose;
	friend UMeshEntityComponentImpl_Skinned;
	friend FEntitySkeletalAnimationModule;

	// The output pose that was written this time around
	FAnimNextGraphLODPose Pose;

	// The mesh we use to determine the final pose format
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> Mesh;

	// Refpose generated from the mesh
	UPROPERTY(Transient)
	FAnimNextGraphReferencePose RefPose;

	// Function to call when a pose is written (on the GT)
	TFunction<void(void)> SignalFunction;

	// Serial number updated each time we write the pose
	uint32 SerialNumber = 0;
};

#undef UE_API