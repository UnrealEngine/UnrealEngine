// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentBaseExecutionState.h"

#include "PCGComponentBase.h"
#include "PCGSubsystem.h"
#include "Graph/PCGGraphPerExecutionCache.h"
#include "Helpers/PCGHelpers.h"

#include "GameFramework/Actor.h"

FPCGComponentBaseExecutionState::FPCGComponentBaseExecutionState(UPCGComponentBase* InComponent)
	: Component(InComponent)
{
	check(Component);
}

int32 FPCGComponentBaseExecutionState::GetSeed() const
{
	return Component->Seed;
}

FString FPCGComponentBaseExecutionState::GetDebugName() const
{
	const AActor* Owner = Component->GetOwner();
	return Owner ? Owner->GetName() : Component->GetName();
}

FTransform FPCGComponentBaseExecutionState::GetTransform() const
{
	const AActor* Owner = Component->GetOwner();
	return Owner ? Owner->GetTransform() : FTransform::Identity;
}

UWorld* FPCGComponentBaseExecutionState::GetWorld() const
{
	return Component->GetWorld();
}

UObject* FPCGComponentBaseExecutionState::GetTarget() const
{
	return Component->GetOwner();
}

bool FPCGComponentBaseExecutionState::HasAuthority() const
{
	const AActor* Owner = Component->GetOwner();
	return Owner && Owner->HasAuthority();
}

FBox FPCGComponentBaseExecutionState::GetBounds() const
{
	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::Bounds, [this]()
	{
		return PCGHelpers::GetGridBounds(Component->GetOwner(), Component);
	});
}

UPCGGraph* FPCGComponentBaseExecutionState::GetGraph() const
{
	return Component->GetGraph();
}

UPCGGraphInstance* FPCGComponentBaseExecutionState::GetGraphInstance() const
{
	return Component->GetGraphInstance();
}

void FPCGComponentBaseExecutionState::Cancel()
{
	Component->CancelGeneration();
}

void FPCGComponentBaseExecutionState::OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources)
{
	Component->OnProcessGraphAborted(bQuiet, bCleanupUnusedResources);
}

bool FPCGComponentBaseExecutionState::IsGenerating() const
{
	return Component->IsGenerating();
}

bool FPCGComponentBaseExecutionState::IsGenerated() const
{
	return Component->bGenerated;
}

FBox FPCGComponentBaseExecutionState::GetGeneratedBounds() const
{
	return Component->LastGeneratedBounds;
}

FPCGTaskId FPCGComponentBaseExecutionState::GetGenerationTaskId() const
{
	return Component->GetGenerationTaskId();
}

FPCGTaskId FPCGComponentBaseExecutionState::Generate(const FGenerateParams& InGenerateParams)
{
	return Component->RequestGeneration(InGenerateParams);
}

FPCGTaskId FPCGComponentBaseExecutionState::Cleanup(const FCleanupParams& InCleanupParams)
{
	return Component->RequestCleanup(InCleanupParams);
}

void FPCGComponentBaseExecutionState::ExecutePreGraph(FPCGContext* InContext)
{
	Component->ExecutePreGraph(InContext);
}

IPCGGraphExecutionSource* FPCGComponentBaseExecutionState::GetOriginalSource() const
{
	return Component;
}

FPCGManagedResourceContainer* FPCGComponentBaseExecutionState::GetManagedResourceContainer()
{
	return &Component->ManagedResourceContainer;
}

FTransactionallySafeCriticalSection* FPCGComponentBaseExecutionState::GetManagedResourceContainerLock()
{
	return &Component->GeneratedResourcesLock;
}

void FPCGComponentBaseExecutionState::OnManagedResourceAdded(UPCGManagedResource* InResource)
{
	Component->OnManagedResourceAdded(InResource);
}

FPCGSourceDataContainer* FPCGComponentBaseExecutionState::GetSourceDataContainer()
{
	return &Component->SourceDataContainer;
}

const FPCGSourceDataContainer* FPCGComponentBaseExecutionState::GetSourceDataContainer() const
{
	return &Component->SourceDataContainer;
}

IPCGBaseSubsystem* FPCGComponentBaseExecutionState::GetSubsystem() const
{
	return Component->GetSubsystem();
}

#if PCG_PROFILING_ENABLED
const PCGUtils::FExtraCapture& FPCGComponentBaseExecutionState::GetExtraCapture() const
{
	return Component->ExtraCapture;
}

PCGUtils::FExtraCapture& FPCGComponentBaseExecutionState::GetExtraCapture()
{
	return Component->ExtraCapture;
}

const FPCGGraphExecutionInspection& FPCGComponentBaseExecutionState::GetInspection() const
{
	return Component->ExecutionInspection;
}

FPCGGraphExecutionInspection& FPCGComponentBaseExecutionState::GetInspection()
{
	return Component->ExecutionInspection;
}
#endif // PCG_PROFILING_ENABLED

#if WITH_EDITOR
bool FPCGComponentBaseExecutionState::WasGeneratedThisSession() const
{
	return Component->bWasGeneratedThisSession;
}
#endif // WITH_EDITOR
