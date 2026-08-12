// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionSubsystem.h"
#include "ExecutionManager.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ExecutionSubsystem)

void UExecutionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	Manager = SystemManager = new FExecutionManager();

	ExecuteHandle = FCoreDelegates::OnBeginFrame.AddLambda([this]() { SystemManager->Execute(FApp::GetDeltaTime()); });
}


void UExecutionSubsystem::Deinitialize()
{
	FCoreDelegates::OnBeginFrame.Remove(ExecuteHandle);
}

void UExecutionSubsystem::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	// Handle memory tracking for execution manager here
	if (SystemManager)
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(SystemManager->GetAllocatedSize());
	}
}

UExecutionSubsystem::UExecutionSubsystem()
{

}

UExecutionSubsystem::~UExecutionSubsystem()
{
	delete SystemManager;
	Manager = SystemManager = nullptr;
}


void UExecutionSubsystem::Reset()
{
	check(Manager != SystemManager);
	Manager = SystemManager;
}

void UExecutionSubsystem::Override(FExecutionManager& InOverrideManager)
{	
	check (Manager == SystemManager); // can't override twice
	Manager = &InOverrideManager;	
}
