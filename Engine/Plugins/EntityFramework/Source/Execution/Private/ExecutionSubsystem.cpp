// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ExecutionSubsystem.h"
#include "ExecutionManager.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ExecutionSubsystem)

namespace ExecutionManagerCvars
{
	// Note: This can be removed once proven stable.
	TAutoConsoleVariable<bool> CVarExecuteAfterInputSampling(
		TEXT("ExecutionManager.ExecuteAfterInputSampling"),
		true,
		TEXT("When true (default), Use FCoreDelegate::OnPostSamplingInput for execution rather than OnBeginFrame."));
}

FExecutionManager* UExecutionSubsystem::ActiveManager = nullptr;

UExecutionSubsystem* UExecutionSubsystem::Get()
{
	return GEngine ? GEngine->GetEngineSubsystem<UExecutionSubsystem>() : nullptr;
}

void UExecutionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	ActiveManager = SystemManager = new FExecutionManager();

	// Store the which delegate we bound to so we unbind from the correct one if the cvar changes after initialize.
	bBoundOnPostSamplingInput = ExecutionManagerCvars::CVarExecuteAfterInputSampling->GetBool();
	FSimpleMulticastDelegate& Delegate = bBoundOnPostSamplingInput ? FCoreDelegates::OnPostSamplingInput : FCoreDelegates::OnBeginFrame;
	ExecuteHandle = Delegate.AddLambda([this]() { SystemManager->Execute(FApp::GetDeltaTime()); });
}

void UExecutionSubsystem::Deinitialize()
{
	FSimpleMulticastDelegate& Delegate = bBoundOnPostSamplingInput ? FCoreDelegates::OnPostSamplingInput : FCoreDelegates::OnBeginFrame;
	Delegate.Remove(ExecuteHandle);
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
	ActiveManager = SystemManager = nullptr;
}

void UExecutionSubsystem::Reset()
{
	check(ActiveManager != SystemManager);
	ActiveManager = SystemManager;
}

void UExecutionSubsystem::Override(FExecutionManager& InOverrideManager)
{	
	check(ActiveManager == SystemManager); // can't override twice
	ActiveManager = &InOverrideManager;
}
