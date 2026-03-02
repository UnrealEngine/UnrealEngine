// Copyright Epic Games, Inc. All Rights Reserved.

#include "ValueBundleImpl_SystemOutput.h"

#include "Graph/UAFSystemOutputComponent.h"

namespace UE::UAF
{

const FAnimNextGraphLODPose* FValueBundleImpl_SystemOutput::GetLODPose() const
{
	ReadSystemOutput();

	return &CachedPose;
}

const FValueBundleHeap* FValueBundleImpl_SystemOutput::GetValueBundle() const
{
	ReadSystemOutput();

	// TODO: Implement this for value runtime
	return &CachedValueBundle;
}

void FValueBundleImpl_SystemOutput::ReadSystemOutput() const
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
