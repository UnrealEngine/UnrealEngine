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

bool UPCGComponentLite::IsPartitioned() const
{
	const UPCGGraph* Graph = GetGraph();
	return Graph && Graph->IsHierarchicalGenerationEnabled() && CanPartition();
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

	return Super::RequestGeneration(InGenerateParams);
}

void UPCGComponentLite::ExecutePreGraph(FPCGContext* InContext)
{
	Super::ExecutePreGraph(InContext);

	// Elements query the self data from worker threads; prime the per-execution cache while on the game thread.
	GetExecutionState().GetSelfData();
	GetOriginalSelfData();
}
