// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PCGInternalHelpers.h"

#include "Graph/PCGGraphExecutor.h"
#include "PCGComponent.h"
#include "PCGSubgraph.h" // FPCGInputForwardingElement

namespace PCGInternalHelpersLocals
{
	class FPCGGenericElementAnyThread : public FPCGGenericElement
	{
	public:
		FPCGGenericElementAnyThread(
			TFunction<bool(FPCGContext*)> InOperation)
			: FPCGGenericElement(InOperation)
		{}

		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return false; }
	};
}

bool UE::FPCGInternalHelpers::RunGraphLocallyBlocking(UPCGComponent* PCGComponent, const FPCGDataCollection& InputData, 
	FPCGDataCollection& OutputData, int32 CyclesToWait, double SleepDurationPerCycle)
{
	using namespace PCGInternalHelpersLocals;

	if (!PCGComponent)
	{
		return false;
	}

	UPCGGraph* Subgraph = PCGComponent->GetGraph();
	if (!Subgraph)
	{
		return false;
	}

	FPCGGraphExecutor LocalGraphExecutor;
	const FPCGTaskId TaskId = LocalGraphExecutor.Schedule(Subgraph, PCGComponent, nullptr,
		MakeShared<FPCGInputForwardingElement>(InputData),
		/*Dependencies*/{},
		/*InFromStack*/ nullptr,
		/*bAllowHierarchicalGeneration*/ false);
	PCGComponent->CurrentGenerationTask = TaskId;

	bool bDone = false;
	const FPCGTaskId FinalTaskId = FPCGGraphExecutorInternalAccess::ScheduleSingleElement(LocalGraphExecutor,
		MakeShared<FPCGGenericElementAnyThread>([&LocalGraphExecutor, &OutputData, TaskId, &bDone](FPCGContext*) -> bool
		{
			LocalGraphExecutor.GetOutputData(TaskId, OutputData);
			bDone = true;
			return true;
		}), 
		false, PCGComponent, { TaskId }, {});

	int32 CycleCount = 0;
	CyclesToWait = FMath::Max(0, CyclesToWait);
	SleepDurationPerCycle = FMath::Max(0, SleepDurationPerCycle);
	LocalGraphExecutor.Execute();

	while (!bDone && CycleCount < CyclesToWait)
	{
		if (SleepDurationPerCycle > 0)
		{
			FPlatformProcess::Sleep(SleepDurationPerCycle);
		}
		LocalGraphExecutor.Execute();
		++CycleCount;
	}
	return bDone;
}