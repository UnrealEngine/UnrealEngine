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

namespace UE::UAF
{
class IPoseAdapter;
}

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

	// Get the LOD we are currently outputting as
	int32 GetLOD() const
	{
		return LOD;
	}

	// Function used to callback into 
	using FGenerateRenderDataFunc = TFunctionRef<void(uint32 InSerialNumber, const FAnimNextGraphLODPose& InPose, const FAnimNextGraphReferencePose& InRefPose)>;

private:
	// FUAFModuleInstanceComponent interface
	UE_API virtual void OnBeginExecution(float InDeltaTime) override;

	// Write the pose
	// @param    InPose    The pose to write
	void WritePose(const FAnimNextGraphLODPose& InPose);

	// Generate the pose etc. for rendering by a mesh.
	// If the serial numbers differ, a callback to the InFunction occurs, otherwise the call is skipped.
	// If the supplied serial number matches the one held in this component, then the pose is assumed to have not been written, so no work needs to occur
	// If the serial number supplied is zero, then the GenerateRenderData call will always be made
	// InFunction can also be skipped if other invariants are not satisfied (e.g. null or mismatched mesh)
	// @param    InSerialNumber    The current serial number that the reader holds
	// @param    InFunction        Function that will be called if conditions are met
	// @return true if the read was successful (i.e. the serial numbers were mismatched)
	UE_API bool GenerateRenderData(uint32 InSerialNumber, FGenerateRenderDataFunc InFunction) const;

	// Called to bind this component to a specific pose adapter (e.g. mesh component)
	UE_API void Bind(UE::UAF::IPoseAdapter& InPoseAdapter);

	// Unbinds from any pose adapter we are currently bound to
	UE_API void Unbind();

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

	// Pose adapter to use for output
	UE::UAF::IPoseAdapter* PoseAdapter = nullptr;

	// The LOD that our system is running at this tick
	int32 LOD = 0;

	// Serial number updated each time we write the pose
	uint32 SerialNumber = 0;
};

#undef UE_API