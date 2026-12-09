// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/PCGComponentBaseTestLeaf.h"

#include "PCGCommon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentBaseTestLeaf)

void UPCGComponentBaseTestSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

#if WITH_EDITOR
	CastChecked<UPCGComponentBaseTestSubsystem>(InThis)->IPCGBaseSubsystem::AddReferencedObjects(Collector);
#endif
}

void UPCGComponentBaseTestSubsystem::TickUntilIdle()
{
	do
	{
		Tick();
	} while (IsAnyGraphCurrentlyExecuting());
}

void UPCGComponentBaseTestSubsystem::OnPCGSourceGenerationDone(IPCGGraphExecutionSource* InExecutionSource, EPCGGenerationStatus InStatus)
{
	GenerationStatuses.Add(InStatus);
	IPCGBaseSubsystem::OnPCGSourceGenerationDone(InExecutionSource, InStatus);
}

FPCGComponentBaseTestLeafExecutionState::FPCGComponentBaseTestLeafExecutionState(UPCGComponentBaseTestLeaf* InComponent)
	: FPCGComponentBaseExecutionState(InComponent)
{
}

UPCGComponentBaseTestLeaf* FPCGComponentBaseTestLeafExecutionState::GetLeaf() const
{
	return static_cast<UPCGComponentBaseTestLeaf*>(Component);
}

FBox FPCGComponentBaseTestLeafExecutionState::GetBounds() const
{
	return GetLeaf()->Bounds;
}

bool FPCGComponentBaseTestLeafExecutionState::IsInPreviewMode() const
{
	return GetLeaf()->bIsInPreviewMode;
}

IPCGBaseSubsystem* FPCGComponentBaseTestLeafExecutionState::GetSubsystem() const
{
	return GetLeaf()->ExecutionSubsystem ? GetLeaf()->ExecutionSubsystem.Get() : FPCGComponentBaseExecutionState::GetSubsystem();
}

UPCGComponentBaseTestLeaf::UPCGComponentBaseTestLeaf(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
	, ExecutionState(this)
{
}

FPCGTaskId UPCGComponentBaseTestLeaf::ScheduleGenerationTasks(bool bForce, uint32 Grid, const TArray<FPCGTaskId>& InDependencies)
{
#if WITH_EDITOR
	ResetLocalChangedBounds();
#endif // WITH_EDITOR

	ClearProceduralInstancesInUse();

	const bool bGenerateThisComponent = (Grid == PCGHiGenGrid::UninitializedGridSize()) || (Grid == GetGenerationGridSize());
	const FPCGTaskId GenerationTask = ScheduleGenerationCompletion(bGenerateThisComponent ? CreateGenerateTask(InDependencies) : InvalidPCGTaskId, /*InLocalSourceTasks=*/{});
	if (GenerationTask != InvalidPCGTaskId)
	{
		ClearPerPinGeneratedOutput();
	}

	return GenerationTask;
}

FPCGTaskId UPCGComponentBaseTestLeaf::ScheduleCleanupTasks(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies)
{
	TArray<FPCGTaskId> CleanupTasks;
	if (const FPCGTaskId CleanupTask = CreateCleanupTask(bReleaseManagedResources, InDependencies); CleanupTask != InvalidPCGTaskId)
	{
		CleanupTasks.Add(CleanupTask);
	}

	return ScheduleCleanupCompletion(bReleaseManagedResources, CleanupTasks);
}

#if WITH_EDITOR
void UPCGComponentBaseTestLeaf::AppendTrackedKeys(FPCGSelectionKeyToSettingsMap& InOutKeysToSettings) const
{
	if (ExtraTrackedKey.IsSet())
	{
		InOutKeysToSettings.FindOrAdd(ExtraTrackedKey.GetValue()).Emplace(/*Settings=*/nullptr, /*bIsCulled=*/true);
	}
}

bool UPCGComponentBaseTestLeaf::IsChangeOriginIgnoredByPolicy(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound, EPCGIgnoreChangeOriginReason& OutReason) const
{
	if (PolicyIgnoredChangeOrigin && InChangeOrigins.Contains(PolicyIgnoredChangeOrigin))
	{
		OutFirstObjectFound = PolicyIgnoredChangeOrigin;
		OutReason = EPCGIgnoreChangeOriginReason::ComponentDisabledLandscapeTracking;
		return true;
	}

	return false;
}
#endif // WITH_EDITOR
