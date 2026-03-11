// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Graph/PCGGraphExecutor.h"

#include "ComputeWorkerInterface.h"
#include "RenderingThread.h"
#include "Components/BoxComponent.h"
#include "ComputeFramework/ComputeFramework.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"

bool PCGGPUTestCommon::ValidateSingleTaggedData(FAutomationTestBase* Test, const FPCGDataCollection& DataCollection, TFunctionRef<bool(const FPCGTaggedData&)> Validator)
{
	if (!Test->TestEqual(TEXT("Data collection contains a single data item"), DataCollection.TaggedData.Num(), 1))
	{
		return false;
	}
	return Validator(DataCollection.TaggedData[0]);
}

FPCGGPUGraphTestRunner::FPCGGPUGraphTestRunner()
{
	// The test actor has no geometry, so GetActorBounds() returns an invalid FBox, which
	// causes CreateGenerateTask to abort. Add a UBoxComponent to give the actor valid bounds.
	UBoxComponent* BoundsBox = NewObject<UBoxComponent>(TestData.TestActor, FName(TEXT("BoundsBox")), RF_Transient);
	BoundsBox->SetBoxExtent(FVector(100.f, 100.f, 100.f));
	BoundsBox->RegisterComponent();
	TestData.TestActor->AddInstanceComponent(BoundsBox);
	if (!TestData.TestActor->GetRootComponent())
	{
		TestData.TestActor->SetRootComponent(BoundsBox);
	}

	Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
}

bool FPCGGPUGraphTestRunner::Execute(const FPCGGPUGraphTestRunnerParams& Params, TArray<FPCGDataCollection>& OutNodeData)
{
	check(Params.Test);

	TestData.TestPCGComponent->SetGraph(Graph);

	TSharedPtr<FPCGGraphExecutor> Executor = MakeShared<FPCGGraphExecutor>();
	Executor->SetKeepIntermediateResults(true);

	TArray<FPCGDataCollection> CapturedOutputs;
	CapturedOutputs.SetNum(Params.CollectOutputDataForNodes.Num());
	TArray<bool> NodeOutputCaptured;
	NodeOutputCaptured.Init(false, Params.CollectOutputDataForNodes.Num());

	// This will execute the graph and run the lambda on each node, which we use to capture output data.
	const FPCGTaskId FinalTaskId = Executor->ScheduleDebugWithTaskCallback(
		TestData.TestPCGComponent,
		[&](FPCGTaskId /*TaskId*/, const UPCGNode* Node, const FPCGDataCollection& Output)
		{
			for (int32 i = 0; i < Params.CollectOutputDataForNodes.Num(); ++i)
			{
				if (Node == Params.CollectOutputDataForNodes[i])
				{
					CapturedOutputs[i] = Output;
					NodeOutputCaptured[i] = true;
					break;
				}
			}
		}
	);

	// Sentinel for execution.
	volatile bool bExecutionComplete = false;
	Executor->ScheduleGeneric(
		[&bExecutionComplete]() { bExecutionComplete = true; return true; },
		TestData.TestPCGComponent,
		{ FinalTaskId }
	);

	constexpr float FakeDeltaTime = 1.f / 30.f;
	constexpr int32 MaxExecuteIterations = 10000;
	UWorld* TestWorld = TestData.TestActor->GetWorld();
	for (int32 i = 0; i < MaxExecuteIterations && !bExecutionComplete; ++i)
	{
		// Fires FPCGModule::Tick (flushing SleepUntilNextFrame unpause callbacks) AND any ExecuteOnGameThread
		// tickers added by the previous iteration.
		FTSTicker::GetCoreTicker().Tick(FakeDeltaTime);

		// Advances any now-unpaused tasks, may enqueue GPU compute work.
		Executor->Execute();

		// Manually dispatches any queued EndOfFrameUpdate compute work for the scene, since without a real render
		// frame the engine never does this automatically.
		if (TestWorld && TestWorld->Scene)
		{
			// todo_pcg: Using this execution group is fine for now, but in the future this will be dictated by the requirements of the compute work.
			ComputeFramework::FlushWork(TestWorld->Scene, ComputeTaskExecutionGroup::EndOfFrameUpdate);
		}

		// Render thread executes the RDG, then calls ExecuteOnGameThread() which registers export callbacks as
		// one-shot core tickers for the next iteration.
		FlushRenderingCommands();
	}

	if (!Params.Test->TestTrue(TEXT("Graph execution completed within iteration limit"), bExecutionComplete))
	{
		Executor->CancelAll();
		return false;
	}

	bool bAllNodeOutputsCaptured = true;
	for (int32 i = 0; i < Params.CollectOutputDataForNodes.Num(); ++i)
	{
		bAllNodeOutputsCaptured &= Params.Test->TestTrue(
			*FString::Printf(TEXT("Output for node %d was captured by debug callback"), i),
			NodeOutputCaptured[i]);
	}
	if (!bAllNodeOutputsCaptured)
	{
		return false;
	}

	if (Params.bReadbackGPUData)
	{
		FlushRenderingCommands();
	}

	OutNodeData.SetNum(Params.CollectOutputDataForNodes.Num());

	// Gather all the output data collections for the requested nodes.
	for (int32 i = 0; i < CapturedOutputs.Num(); ++i)
	{
		for (const FPCGTaggedData& TaggedData : CapturedOutputs[i].TaggedData)
		{
			if (Params.bReadbackGPUData)
			{
				if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(TaggedData.Data))
				{
					UPCGProxyForGPUData::FReadbackResult Result;
					constexpr int32 MaxReadbackIterations = 10000;
					for (int32 ReadbackIter = 0; ReadbackIter < MaxReadbackIterations; ++ReadbackIter)
					{
						Result = Proxy->GetCPUData(nullptr);
						if (Result.bComplete)
						{
							break;
						}

						FPlatformProcess::SleepNoStats(0.001f);
						FlushRenderingCommands();
					}

					if (!Params.Test->TestTrue(TEXT("GPU->CPU readback completed"), Result.bComplete))
					{
						return false;
					}

					if (!Params.Test->TestNotNull(TEXT("Readback produced a data object"), Result.TaggedData.Data.Get()))
					{
						return false;
					}

					OutNodeData[i].TaggedData.Add(Result.TaggedData);
					continue;
				}
			}

			OutNodeData[i].TaggedData.Add(TaggedData);
		}
	}

	if (!Params.Test->TestFalse(TEXT("All generation should be complete"), Executor->IsAnyGraphCurrentlyExecuting()))
	{
		Executor->CancelAll();
		return false;
	}

	return true;
}

#endif // WITH_EDITOR
