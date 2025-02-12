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

TSharedPtr<FPCGGraphExecutor> UE::FPCGInternalHelpers::CreateExecutor()
{
	return MakeShared<FPCGGraphExecutor>();
}

void UE::FPCGInternalHelpers::ExecuteExecutor(FPCGGraphExecutor& Executor)
{
	Executor.Execute();
}

#if WITH_EDITOR
void UE::FPCGInternalHelpers::NotifyGraphChanged(FPCGGraphExecutor& Executor, UPCGGraph* Graph, EPCGChangeType ChangeType)
{
	Executor.NotifyGraphChanged(Graph, ChangeType);
}
#endif // WITH_EDITOR

bool UE::FPCGInternalHelpers::ScheduleOnExecutorAndWait(FPCGGraphExecutor& Executor,
	UPCGComponent* PCGComponent, const FPCGDataCollection& InputData,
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

	const FPCGTaskId TaskId = Executor.Schedule(Subgraph, PCGComponent, nullptr,
		MakeShared<FPCGInputForwardingElement>(InputData),
		/*Dependencies*/{},
		/*InFromStack*/ nullptr,
		/*bAllowHierarchicalGeneration*/ false);
	PCGComponent->CurrentGenerationTask = TaskId;

	// Schedule a task to get the data out and mark as completed when done. Pass a weak pointer
	//  that we'll fill out if we didn't time out.
	struct FOutputState
	{
		FPCGDataCollection Output;
		bool bDone = false;
	};
	TSharedPtr<FOutputState> OutputState = MakeShared<FOutputState>();

	FPCGGraphExecutorInternalAccess::ScheduleSingleElement(Executor,
		MakeShared<FPCGGenericElementAnyThread>([&Executor, OutputStateWeak = OutputState.ToWeakPtr(), TaskId](FPCGContext*) -> bool
		{
			TSharedPtr<FOutputState> OutputStatePinned = OutputStateWeak.Pin();
			if (OutputStatePinned.IsValid())
			{
				Executor.GetOutputData(TaskId, OutputStatePinned->Output);
				OutputStatePinned->bDone = true;
			}
			return true;
		}), 
		false, PCGComponent, { TaskId }, {});

	int32 CycleCount = 0;
	CyclesToWait = FMath::Max(0, CyclesToWait);
	SleepDurationPerCycle = FMath::Max(0, SleepDurationPerCycle);
	
	while (!OutputState->bDone && CycleCount < CyclesToWait)
	{
		if (SleepDurationPerCycle > 0)
		{
			FPlatformProcess::Sleep(SleepDurationPerCycle);
		}
		++CycleCount;
	}
	if (OutputState->bDone)
	{
		OutputData = OutputState->Output;
		return true;
	}
	// TODO: If we fail, we should go ahead and cancel this execution (unless we decide to not time out at all,
	//  once we are able to use the proper PCG executor?). However this would require a threadsafe way to cancel,
	//  since this function gets called from worker threads.

	return false;
}