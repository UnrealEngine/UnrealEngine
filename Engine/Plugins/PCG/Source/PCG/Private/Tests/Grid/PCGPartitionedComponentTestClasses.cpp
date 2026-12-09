// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Grid/PCGPartitionedComponentTestClasses.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPartitionedComponentTestClasses)

#if WITH_EDITOR
void UPCGPartitionedComponentOrderTestProbe::Observe(EPCGComponentOrderTestEvent Event)
{
	if (Observer)
	{
		Observer(Event, this);
	}
	else if (UPCGPartitionedComponentOrderTestProbe* Original = Cast<UPCGPartitionedComponentOrderTestProbe>(GetOriginalComponentBase()); Original && Original != this && Original->Observer)
	{
		Original->Observer(Event, this);
	}
}

void UPCGPartitionedComponentOrderTestProbe::OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType)
{
	Observe(EPCGComponentOrderTestEvent::GraphChanged);
	Super::OnGraphChanged(InGraph, ChangeType);
}

void UPCGPartitionedComponentOrderTestProbe::DirtyGenerated(EPCGComponentDirtyFlag DirtyFlag, bool bDispatchToLocalSources)
{
	Observe(EPCGComponentOrderTestEvent::DirtyGenerated);
	Super::DirtyGenerated(DirtyFlag, bDispatchToLocalSources);
}

void UPCGPartitionedComponentOrderTestProbe::StartGenerationInProgress()
{
	Observe(EPCGComponentOrderTestEvent::StartGeneration);
	Super::StartGenerationInProgress();
}

void UPCGPartitionedComponentOrderTestProbe::OnComponentDestroyedBeforeUnregister()
{
	Observe(EPCGComponentOrderTestEvent::DestroyBeforeSuper);
	Super::OnComponentDestroyedBeforeUnregister();
	Observe(EPCGComponentOrderTestEvent::DestroyAfterSuper);
}

void UPCGPartitionedComponentOrderTestProbe::OnTransientStateChanged(EPCGEditorDirtyMode NewEditingMode, bool bGeneratedContentChanged)
{
	Super::OnTransientStateChanged(NewEditingMode, bGeneratedContentChanged);
	Observe(EPCGComponentOrderTestEvent::TransientStateAfterSuper);
}
#endif // WITH_EDITOR
