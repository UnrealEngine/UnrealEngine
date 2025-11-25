// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectPtr.h"

class USkeletalMesh;
struct FAnimNextGraphLODPose;
struct FAnimNextGraphReferencePose;
struct FUAFOutputPoseComponent;

namespace UE::UAF
{
struct FModuleTaskContext;
}

namespace UE::UAF
{

// Interface used by any host that wants to read a pose from a UAF system
// Register this with FUAFOutputPoseComponent
class IPoseAdapter
{
public:
	virtual ~IPoseAdapter() = default;
	
	// All input data required to generate a pose
	struct FInputData
	{
		// Mesh to use
		TObjectPtr<USkeletalMesh> SkeletalMesh;

		// LOD to run at
		int32 LOD = 0;
	};

private:
	friend struct ::FUAFOutputPoseComponent;

	// Called back on a worker thread by FUAFOutputPoseComponent to retrieve the LOD and mesh to use when system execution begins
	// The mesh & LOD is then consistent across a system's execution
	// Consistency is validated with an ensure() in FUAFOutputPoseComponent prior to calling back via GenerateRenderData
	virtual FInputData GetPoseInput() const = 0;

	// Called back on a worker thread by FUAFOutputPoseComponent when a pose is written
	virtual void SignalPoseWritten(const UE::UAF::FModuleTaskContext& InContext) = 0;
};

}
