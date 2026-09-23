// Copyright Epic Games, Inc. All Rights Reserved.

#include "VirtualValueBundle_SystemOutput.h"

#include "Graph/UAFSystemOutputComponent.h"
#include "Module/UAFWeakSystemReference.h"
#include "UAF/ValueRuntime/ValueBundle.h"

namespace UE::UAF
{

const FAnimNextGraphLODPose* FVirtualValueBundle_SystemOutput::GetLODPose() const
{
	ReadSystemOutput();

	return &CachedPose;
}

const FPoseValueBundleSnapshot* FVirtualValueBundle_SystemOutput::GetValueBundleSnapshot() const
{
	ReadSystemOutput();

	// TODO: Implement this for value runtime
	return nullptr;
}

void FVirtualValueBundle_SystemOutput::ReadSystemOutput() const
{
	// TODO: Implement this for value runtime
	auto PoseReader = [this](uint32 InSerialNumber, const FAnimNextGraphLODPose& InPose, const FAnimNextGraphReferencePose& InRefPose)
	{
		SerialNumber = InSerialNumber;
		CachedPose = InPose;
	};

	SystemReference.ReadComponent<FUAFSystemOutputComponent>([this, &PoseReader](TConstStructView<FUAFSystemOutputComponent> InStructView)
	{
		const FUAFSystemOutputComponent& SystemOutputComponent = InStructView.Get<FUAFSystemOutputComponent>();
		SystemOutputComponent.ReadOutput(SerialNumber, PoseReader);
	});
}

}

void FUAFValueBundle::SetAsSystemOutput(const FUAFWeakSystemReference& InSystemReference)
{
	SetAs<UE::UAF::FVirtualValueBundle_SystemOutput>(InSystemReference);
}
