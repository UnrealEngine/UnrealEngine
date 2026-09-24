// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/PCGComponentBaseTestLeaf.h"

#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentBaseTestLeaf)

UPCGComponentBaseTestLeaf::UPCGComponentBaseTestLeaf(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	ExecutionState.Component = this;
}

int32 FPCGComponentBaseTestLeafExecutionState::GetSeed() const
{
	check(Component);
	return Component->Seed;
}

FString FPCGComponentBaseTestLeafExecutionState::GetDebugName() const
{
	check(Component);
	return Component->GetName();
}

UWorld* FPCGComponentBaseTestLeafExecutionState::GetWorld() const
{
	check(Component);
	return Component->GetWorld();
}

UObject* FPCGComponentBaseTestLeafExecutionState::GetTarget() const
{
	check(Component);
	return Component->GetOwner();
}

FTransform FPCGComponentBaseTestLeafExecutionState::GetTransform() const
{
	check(Component);
	return Component->GetOwner() ? Component->GetOwner()->GetTransform() : FTransform::Identity;
}

UPCGGraph* FPCGComponentBaseTestLeafExecutionState::GetGraph() const
{
	check(Component);
	return Component->GetGraph();
}

UPCGGraphInstance* FPCGComponentBaseTestLeafExecutionState::GetGraphInstance() const
{
	check(Component);
	return Component->GetGraphInstance();
}

bool FPCGComponentBaseTestLeafExecutionState::IsGenerating() const
{
	check(Component);
	return Component->IsGenerating();
}

bool FPCGComponentBaseTestLeafExecutionState::IsGenerated() const
{
	check(Component);
	return Component->bGenerated;
}

FBox FPCGComponentBaseTestLeafExecutionState::GetGeneratedBounds() const
{
	check(Component);
	return Component->LastGeneratedBounds;
}

FPCGTaskId FPCGComponentBaseTestLeafExecutionState::GetGenerationTaskId() const
{
	check(Component);
	return Component->GetGenerationTaskId();
}

bool FPCGComponentBaseTestLeafExecutionState::IsInPreviewMode() const
{
	check(Component);
	return Component->bIsInPreviewMode;
}

IPCGGraphExecutionSource* FPCGComponentBaseTestLeafExecutionState::GetOriginalSource() const
{
	check(Component);
	return Component;
}

FPCGManagedResourceContainer* FPCGComponentBaseTestLeafExecutionState::GetManagedResourceContainer()
{
	check(Component);
	return &Component->ManagedResourceContainer;
}

FTransactionallySafeCriticalSection* FPCGComponentBaseTestLeafExecutionState::GetManagedResourceContainerLock()
{
	check(Component);
	return &Component->GeneratedResourcesLock;
}

void FPCGComponentBaseTestLeafExecutionState::OnManagedResourceAdded(UPCGManagedResource* InResource)
{
	check(Component);
	Component->OnManagedResourceAdded(InResource);
}

FPCGSourceDataContainer* FPCGComponentBaseTestLeafExecutionState::GetSourceDataContainer()
{
	check(Component);
	return &Component->SourceDataContainer;
}

const FPCGSourceDataContainer* FPCGComponentBaseTestLeafExecutionState::GetSourceDataContainer() const
{
	check(Component);
	return &Component->SourceDataContainer;
}

#if PCG_PROFILING_ENABLED
const PCGUtils::FExtraCapture& FPCGComponentBaseTestLeafExecutionState::GetExtraCapture() const
{
	check(Component);
	return Component->ExtraCapture;
}

PCGUtils::FExtraCapture& FPCGComponentBaseTestLeafExecutionState::GetExtraCapture()
{
	check(Component);
	return Component->ExtraCapture;
}

const FPCGGraphExecutionInspection& FPCGComponentBaseTestLeafExecutionState::GetInspection() const
{
	check(Component);
	return Component->ExecutionInspection;
}

FPCGGraphExecutionInspection& FPCGComponentBaseTestLeafExecutionState::GetInspection()
{
	check(Component);
	return Component->ExecutionInspection;
}
#endif // PCG_PROFILING_ENABLED

#if WITH_EDITOR
bool FPCGComponentBaseTestLeafExecutionState::WasGeneratedThisSession() const
{
	check(Component);
	return Component->bWasGeneratedThisSession;
}
#endif // WITH_EDITOR
