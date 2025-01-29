// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Containers/SpscQueue.h"

struct FAnimNextModuleInstance;

namespace UE::AnimNext
{
	struct FScheduleContext;
	struct FModuleTaskContext;
}

namespace UE::AnimNext
{

// Multicast delegate called before module events
using FOnPreModuleEvent = TTSMulticastDelegate<void(const FModuleTaskContext& InContext)>;

struct FModuleEventTickFunction : public FTickFunction
{
	FModuleEventTickFunction()
	{
		ModuleInstance = nullptr;
		EventName = NAME_None;
		bCanEverTick = true;
		bStartWithTickEnabled = true;
		bRunOnAnyThread = true;
	}

	// FTickFunction interface
	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;

	void Run(float DeltaTime);

#if WITH_EDITOR
	// Called standalone to run a whole module's init & work in one call. Expensive and editor only.
	// Intended to be used outside of a ticking context, such as a non-ticking world or forced initialization.
	static void InitializeAndRunModule(FAnimNextModuleInstance& InModuleInstance);
#endif

	void AddSubsequent(UObject* InObject, FTickFunction& InTickFunction);
	void RemoveSubsequent(UObject* InObject, FTickFunction& InTickFunction);
	void RemoveAllExternalSubsequents();

	FAnimNextModuleInstance* ModuleInstance = nullptr;

	// Tasks queued to execute once per event
	TSpscQueue<TUniqueFunction<void(const FModuleTaskContext&)>> PreExecuteTasks;
	TSpscQueue<TUniqueFunction<void(const FModuleTaskContext&)>> PostExecuteTasks;

	// Multicast delegate called before this event
	FOnPreModuleEvent OnPreModuleEvent;

	FName EventName;

	bool bUserEvent = false;

	// External dependencies that this tick function needs to unregister when it is destroyed
	TArray<FTickPrerequisite> ExternalSubsequents;
};

struct FModuleEndTickFunction : public FTickFunction
{
	FModuleEndTickFunction()
	{
		ModuleInstance = nullptr;
		bCanEverTick = true;
		bStartWithTickEnabled = true;
		bRunOnAnyThread = true;
	}

	// FTickFunction interface
	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;

	void Run(float DeltaTime);

	FAnimNextModuleInstance* ModuleInstance = nullptr;
};


}