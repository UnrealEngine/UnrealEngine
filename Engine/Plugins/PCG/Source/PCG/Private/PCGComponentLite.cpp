// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentLite.h"

#include "PCGGraph.h"
#include "PCGModule.h"
#include "Helpers/PCGHelpers.h"

#include "CoreGlobals.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentLite)

UPCGComponentLite::UPCGComponentLite(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
	, ExecutionState(this)
{
}

IPCGGraphExecutionState& UPCGComponentLite::GetExecutionState()
{
	return ExecutionState;
}

const IPCGGraphExecutionState& UPCGComponentLite::GetExecutionState() const
{
	return ExecutionState;
}

bool UPCGComponentLite::IsGenerationSupported() const
{
#if WITH_EDITOR
	const UWorld* World = GetWorld();
	return World && World->WorldType == EWorldType::Editor && !PCGHelpers::IsRuntimeOrPIE();
#else
	return false;
#endif
}

FPCGTaskId UPCGComponentLite::RequestGeneration(const IPCGGraphExecutionState::FGenerateParams& InGenerateParams)
{
	if (!IsGenerationSupported())
	{
		UE_LOGF(LogPCG, Log, "[%ls] Generation request ignored: a Lite PCG component generates in editor worlds only.", *ExecutionState.GetDebugName());
		return InvalidPCGTaskId;
	}

	const UPCGGraph* Graph = GetGraph();
	if (Graph && Graph->IsHierarchicalGenerationEnabled())
	{
		UE_LOGF(LogPCG, Warning, "[%ls] Graph '%ls' uses hierarchical generation, which requires partitioned execution. A Lite PCG component does not support partitioned execution yet: generation refused.", *ExecutionState.GetDebugName(), *Graph->GetName());
		return InvalidPCGTaskId;
	}

	return Super::RequestGeneration(InGenerateParams);
}

void UPCGComponentLite::ExecutePreGraph(FPCGContext* InContext)
{
	Super::ExecutePreGraph(InContext);

	// Elements query these from worker threads; prime the per-execution cache while on the game thread.
	GetExecutionState().GetLocalSpaceBounds();
	GetExecutionState().GetSelfData();
}
