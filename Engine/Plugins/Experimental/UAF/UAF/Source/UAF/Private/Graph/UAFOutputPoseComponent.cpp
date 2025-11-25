// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/UAFOutputPoseComponent.h"

#include "AnimationRuntime.h"
#include "IPoseAdapter.h"
#include "ReferencePose.h"
#include "Engine/SkeletalMesh.h"
#include "Graph/AnimNext_LODPose.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/ModuleEvents.h"
#include "Module/ModuleTaskContext.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

void FUAFOutputPoseComponent::OnBeginExecution(float InDeltaTime)
{
	// Grab all the info we need to run the system this time around & generate/get the reference pose
	if (PoseAdapter != nullptr)
	{
		UE::UAF::IPoseAdapter::FInputData InputData = PoseAdapter->GetPoseInput();
		USkeletalMesh* OldMesh = Mesh;
		Mesh = InputData.SkeletalMesh;
		LOD = InputData.LOD;

		if (Mesh)
		{
			if (Mesh != OldMesh)
			{
				RefPose.ReferencePose = UE::UAF::FDataRegistry::Get()->GetOrGenerateReferencePose(Mesh);
			}
		}
		else
		{
			RefPose.ReferencePose = UE::UAF::FDataHandle();
		}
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

	if (PoseAdapter != nullptr)
	{
		PoseAdapter->SignalPoseWritten(UE::UAF::FModuleTaskContext(GetModuleInstance()));
	}
}

bool FUAFOutputPoseComponent::GenerateRenderData(uint32 InSerialNumber, FGenerateRenderDataFunc InFunction) const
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

	if (PoseAdapter == nullptr)
	{
		return false;
	}

	// Validate that the input we are transmitting matches the expected mesh of the adapter
	// It is the assumed responsibility of client systems to ensure consistency of the mesh across the frame.
	// It may be necessary when switching mesh mid-frame to recreate a new system to perform the work again.
	// Note LOD can vary across the frame due to streaming and unfenced other LOD calculations, so clients must deal with LODs that are
	// inconsistent between OnBeginExecution's GetPoseInput and this call
	UE::UAF::IPoseAdapter::FInputData InputData = PoseAdapter->GetPoseInput();
	if (ensure(InputData.SkeletalMesh == Mesh))
	{
		InFunction(SerialNumber, Pose, RefPose);
		return true;
	}

	return false;
}

void FUAFOutputPoseComponent::Bind(UE::UAF::IPoseAdapter& InPoseAdapter)
{
	ensure(PoseAdapter == nullptr);	// Should unbind first
	PoseAdapter = &InPoseAdapter;
}

void FUAFOutputPoseComponent::Unbind()
{
	ensure(PoseAdapter != nullptr);	// Should bind first
	PoseAdapter = nullptr;
}