// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "PCGComponent.h"
#include "Data/PCGPointArrayData.h"
#include "Graph/PCGGraphExecutor.h"
#include "Tests/PCGTestsCommon.h"

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGGraphExecutorTests, FPCGTestBaseClass, "Plugins.PCG.GraphExecutor.Tests", PCGTestsCommon::TestFlags | EAutomationTestFlags::Disabled)

bool FPCGGraphExecutorTests::RunTest(const FString& Parameters)
{
	bool bTestPassed = true;

	constexpr int ComponentsNum = 3;

	TArray<PCGTestsCommon::FTestData> TestData;
	TestData.SetNum(ComponentsNum);

	TSharedPtr<FPCGGraphExecutor> Executor = MakeShared<FPCGGraphExecutor>();
	TArray<TArray<FPCGTaskId>> Tasks;
	TArray<TArray<bool>> bExecuted;
	TArray<TArray<bool>> bAborted;

	auto AddTasks = [&](int TasksPerComponent)
	{
		Tasks.SetNum(ComponentsNum);
		bExecuted.SetNum(ComponentsNum);
		bAborted.SetNum(ComponentsNum);

		for (int ComponentIndex = 0; ComponentIndex < ComponentsNum; ++ComponentIndex)
		{
			TArray<FPCGTaskId>& ComponentTasks = Tasks[ComponentIndex];
			ComponentTasks.SetNum(TasksPerComponent);
			bExecuted[ComponentIndex].Init(false, TasksPerComponent);
			bAborted[ComponentIndex].Init(false, TasksPerComponent);

			for (int TaskIndex = 0; TaskIndex < TasksPerComponent; ++TaskIndex)
			{
				TArray<FPCGTaskId> PreviousTasks;

				if (ComponentIndex != 0)
				{
					PreviousTasks.Add(Tasks[ComponentIndex - 1][TaskIndex]);
				}

				if (TaskIndex != 0)
				{
					PreviousTasks.Add(Tasks[ComponentIndex][TaskIndex - 1]);
				}

				ComponentTasks[TaskIndex] = Executor->ScheduleGeneric(
					[&bExecuted, ComponentIndex, TaskIndex]()
					{
						bExecuted[ComponentIndex][TaskIndex] = true;
						return true;
					},
					[&bAborted, ComponentIndex, TaskIndex]()
					{
						bAborted[ComponentIndex][TaskIndex] = true;
					}, TestData[ComponentIndex].TestPCGComponent, PreviousTasks);
			}
		}
	};

	auto ExecuteNTimes = [&Executor](int NTimes)
	{
		for (int i = 0; i < NTimes; ++i)
		{
			Executor->Execute();
		}
	};

	auto ExecuteAll = [&ExecuteNTimes]()
	{
		ExecuteNTimes(1024);
	};

	// First test: schedule all three tasks, and cancel them, checking that the appropriate number is cancelled.
	{
		AddTasks(1);
		Executor->Cancel(TestData[0].TestPCGComponent);
		ExecuteAll();

		bTestPassed &= TestTrue(TEXT("Expect that no tasks are executed"), !bExecuted[0][0] && !bExecuted[1][0] && !bExecuted[2][0]);
		bTestPassed &= TestTrue(TEXT("Expect that all tasks are aborted"), bAborted[0][0] && bAborted[1][0] && bAborted[2][0]);

		AddTasks(1);
		Executor->Cancel(TestData[1].TestPCGComponent);
		ExecuteAll();

		bTestPassed &= TestTrue(TEXT("Expect that only task from A is executed"), bExecuted[0][0] && !bExecuted[1][0] && !bExecuted[2][0]);
		bTestPassed &= TestTrue(TEXT("Expect that only task from A is not aborted"), !bAborted[0][0] && bAborted[1][0] && bAborted[2][0]);

		AddTasks(1);
		Executor->Cancel(TestData[2].TestPCGComponent);
		ExecuteAll();

		bTestPassed &= TestTrue(TEXT("Expect that only task from C is not executed"), bExecuted[0][0] && bExecuted[1][0] && !bExecuted[2][0]);
		bTestPassed &= TestTrue(TEXT("Expect that onlt task from C is aborted"), !bAborted[0][0] && !bAborted[1][0] && bAborted[2][0]);

		AddTasks(1);
		ExecuteAll();

		bTestPassed &= TestTrue(TEXT("Expect that all tasks are executed"), bExecuted[0][0] && bExecuted[1][0] && bExecuted[2][0]);
		bTestPassed &= TestTrue(TEXT("Expect that no tasks are aborted"), !bAborted[0][0] && !bAborted[1][0] && !bAborted[2][0]);
	}

	// Set editor frame time to zero so we can accurately control execution
	bool PreviousWasMultithreaded = PCGGraphExecutor::CVarGraphMultithreading.GetValueOnAnyThread();
	PCGGraphExecutor::CVarGraphMultithreading->Set(false);
	float PreviousEditorFrameTime = PCGGraphExecutor::CVarEditorTimePerFrame.GetValueOnAnyThread();
	PCGGraphExecutor::CVarEditorTimePerFrame->Set(0.0f);

	// Second test: execute partially, then cancel
	{
		const int TasksPerComponent = 3;
		const int ExecutionPhasesCount = 4;

		for (int TaskIndex = 0; TaskIndex <= ComponentsNum * TasksPerComponent * ExecutionPhasesCount; ++TaskIndex)
		{
			int ComponentIndex = TaskIndex / (TasksPerComponent * ExecutionPhasesCount);
			int ComponentTaskIndex = (TaskIndex / ExecutionPhasesCount) % TasksPerComponent;
			int ExecutionPhaseIndex = TaskIndex % ExecutionPhasesCount;

			AddTasks(TasksPerComponent);
			ExecuteNTimes(TaskIndex);

			FPCGTaskId FirstTaskCancelled = InvalidPCGTaskId;

			if (ComponentIndex < ComponentsNum)
			{
				FirstTaskCancelled = Tasks[ComponentIndex][ComponentTaskIndex];
				Executor->Cancel(TestData[ComponentIndex].TestPCGComponent);
			}

			// Finish execution
			ExecuteAll();

			// Perform validation
			bool bTestIterationPassed = true;
			for (int ValidationComponentIndex = 0; ValidationComponentIndex < ComponentsNum; ++ValidationComponentIndex)
			{
				for (int ValidationTaskIndex = 0; ValidationTaskIndex < TasksPerComponent; ++ValidationTaskIndex)
				{
					bool bShouldBeExecuted;
					bool bShouldBeAborted;

					if (Tasks[ValidationComponentIndex][ValidationTaskIndex] == FirstTaskCancelled)
 					{
						bShouldBeExecuted = (ExecutionPhaseIndex == 3);
						bShouldBeAborted = true;
					}
					else
					{
						bShouldBeExecuted = Tasks[ValidationComponentIndex][ValidationTaskIndex] < FirstTaskCancelled;
						bShouldBeAborted = Tasks[ValidationComponentIndex][ValidationTaskIndex] >= FirstTaskCancelled;
					}

					bTestIterationPassed &= (bExecuted[ValidationComponentIndex][ValidationTaskIndex] == bShouldBeExecuted);
					bTestIterationPassed &= (bAborted[ValidationComponentIndex][ValidationTaskIndex] == bShouldBeAborted);
				}
			}

			bTestPassed &= TestTrue(FString::Printf(TEXT("Iteration %d failed"), TaskIndex), bTestIterationPassed);
		}
	}

	PCGGraphExecutor::CVarGraphMultithreading->Set(PreviousWasMultithreaded);
	PCGGraphExecutor::CVarEditorTimePerFrame->Set(PreviousEditorFrameTime);

	return bTestPassed;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGGraphExecutorTaskInputTest, FPCGTestBaseClass, "Plugins.PCG.GraphExecutor.TaskInput", PCGTestsCommon::TestFlags)

bool FPCGGraphExecutorTaskInputTest::RunTest(const FString& Parameters)
{
	auto CheckTaggedDatum = [this](const FString& Description, const FPCGTaggedData& Actual, const FPCGTaggedData& Expected)
	{
		TestTrue(Description + TEXT(" data pointer"), Actual.Data == Expected.Data);
		TestTrue(Description + TEXT(" tags"), Actual.Tags.Num() == Expected.Tags.Num() && Actual.Tags.Includes(Expected.Tags));
		TestEqual(Description + TEXT(" pin"), Actual.Pin, Expected.Pin);
		TestEqual(Description + TEXT(" pinless flag"), Actual.bPinlessData, Expected.bPinlessData);
		TestEqual(Description + TEXT(" shared flag"), Actual.bIsUsedMultipleTimes, Expected.bIsUsedMultipleTimes);
		TestEqual(Description + TEXT(" original index"), Actual.OriginalIndex, Expected.OriginalIndex);
	};

	FPCGGraphExecutor Executor;
	FPCGDataCollection& Source = Executor.TaskOutputs.Add(1).DataCollection;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		UPCGPointArrayData* PointData = NewObject<UPCGPointArrayData>();
		TestNotNull(TEXT("Point data"), PointData);
		if (PointData == nullptr)
		{
			return false;
		}

		FPCGTaggedData& Datum = Source.TaggedData.Emplace_GetRef();
		Datum.Data = PointData;
		Datum.Pin = Index == 1 ? TEXT("Other") : TEXT("Out");
		Datum.Tags.Add(FString::Printf(TEXT("Tag%d"), Index));
		Datum.bPinlessData = Index != 1;
		Datum.bIsUsedMultipleTimes = Index == 2;
		Datum.OriginalIndex = 10 + Index;
		Source.DataCrcs.Emplace(100 + Index);
	}

	const FPCGDataCollection OriginalSource = Source;
	const FPCGPinProperties Upstream(TEXT("Out"));
	FPCGPinProperties Downstream(TEXT("In"));
	const uint32 PinCrc = FCrc::StrCrc32(TEXT("In"));
	FPCGCrc ExpectedFirstCrc(100);
	ExpectedFirstCrc.Combine(PinCrc);
	FPCGCrc ExpectedLastCrc(102);
	ExpectedLastCrc.Combine(PinCrc);

	// Existing inputs must survive appending, filtering and relabelling subsequent inputs.
	FPCGGraphTask Task;
	Task.TaskInput.AddData(Source.TaggedData[1], Source.DataCrcs[1]);
	Task.Inputs.Emplace(1, Upstream, Downstream);
	FPCGGraphExecutor::FTaskIds ReadResults;
	Executor.BuildTaskInput(Task, ReadResults);
	TestEqual(TEXT("Only matching entries appended"), Task.TaskInput.TaggedData.Num(), 3);
	TestEqual(TEXT("Matching CRC count"), Task.TaskInput.DataCrcs.Num(), 3);
	if (Task.TaskInput.TaggedData.Num() != 3 || Task.TaskInput.DataCrcs.Num() != 3)
	{
		return false;
	}

	TestTrue(TEXT("Existing datum preserved"), Task.TaskInput.TaggedData[0] == OriginalSource.TaggedData[1]);
	TestTrue(TEXT("Existing CRC preserved"), Task.TaskInput.DataCrcs[0] == OriginalSource.DataCrcs[1]);
	TestTrue(TEXT("Tags retain source order"), Task.TaskInput.TaggedData[1].Tags.Contains(TEXT("Tag0")) && Task.TaskInput.TaggedData[2].Tags.Contains(TEXT("Tag2")));
	TestEqual(TEXT("First datum relabelled"), Task.TaskInput.TaggedData[1].Pin, Downstream.Label);
	TestEqual(TEXT("Last datum relabelled"), Task.TaskInput.TaggedData[2].Pin, Downstream.Label);
	TestTrue(TEXT("Shared input marked"), Task.TaskInput.TaggedData[1].bIsUsedMultipleTimes && Task.TaskInput.TaggedData[2].bIsUsedMultipleTimes);
	TestTrue(TEXT("First CRC combined once"), Task.TaskInput.DataCrcs[1] == ExpectedFirstCrc);
	TestTrue(TEXT("Last CRC combined once"), Task.TaskInput.DataCrcs[2] == ExpectedLastCrc);
	TestTrue(TEXT("Source data unchanged"), Source.TaggedData == OriginalSource.TaggedData);
	TestFalse(TEXT("Source usage unchanged"), Source.TaggedData[0].bIsUsedMultipleTimes);
	TestTrue(TEXT("Source CRCs unchanged"), Source.DataCrcs == OriginalSource.DataCrcs);
	TestEqual(TEXT("One predecessor marked read"), ReadResults.Num(), 1);

	CheckTaggedDatum(TEXT("Existing datum"), Task.TaskInput.TaggedData[0], OriginalSource.TaggedData[1]);
	for (int32 Index = 0; Index < OriginalSource.TaggedData.Num(); ++Index)
	{
		CheckTaggedDatum(FString::Printf(TEXT("Source datum %d"), Index), Source.TaggedData[Index], OriginalSource.TaggedData[Index]);
	}

	for (int32 Index = 0; Index < 2; ++Index)
	{
		FPCGTaggedData Expected = OriginalSource.TaggedData[Index * 2];
		Expected.Pin = Downstream.Label;
		Expected.bIsUsedMultipleTimes = true;
		CheckTaggedDatum(FString::Printf(TEXT("Appended datum %d"), Index), Task.TaskInput.TaggedData[Index + 1], Expected);
	}

	// Single-data pins keep the first match, including its CRC, and reject subsequent connections.
	Downstream.bAllowMultipleData = false;
	Task = FPCGGraphTask();
	Task.TaskInput.AddData(Source.TaggedData[1], Source.DataCrcs[1]);
	Task.Inputs.Emplace(1, Upstream, Downstream);
	Task.Inputs.Emplace(1, Upstream, Downstream);
	AddExpectedMessage(TEXT("too many data items arriving on single data pin"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 4);
	Executor.BuildTaskInput(Task, ReadResults);
	TestEqual(TEXT("Single-data pin keeps one match"), Task.TaskInput.TaggedData.Num(), 2);
	TestEqual(TEXT("Discarded CRCs removed"), Task.TaskInput.DataCrcs.Num(), 2);
	if (Task.TaskInput.TaggedData.Num() != 2 || Task.TaskInput.DataCrcs.Num() != 2)
	{
		return false;
	}

	TestTrue(TEXT("Single-data pin keeps first tag"), Task.TaskInput.TaggedData[1].Tags.Contains(TEXT("Tag0")));
	TestTrue(TEXT("Single-data pin keeps first CRC"), Task.TaskInput.DataCrcs[1] == ExpectedFirstCrc);

	// CRCs can be absent. Their append offset must not be inferred from the tagged-data count.
	Task = FPCGGraphTask();
	Task.TaskInput.TaggedData.Add(Source.TaggedData[1]);
	Task.Inputs.Emplace(1, Upstream, Downstream);
	Task.Inputs[0].bIsUsedMultipleTimes = false;
	Executor.BuildTaskInput(Task, ReadResults);
	TestEqual(TEXT("Independent CRC append offset"), Task.TaskInput.DataCrcs.Num(), 1);
	if (Task.TaskInput.TaggedData.Num() != 2 || Task.TaskInput.DataCrcs.Num() != 1)
	{
		return false;
	}

	TestTrue(TEXT("Appended CRC still combined"), Task.TaskInput.DataCrcs[0] == ExpectedFirstCrc);
	TestFalse(TEXT("Exclusive input stays exclusive"), Task.TaskInput.TaggedData[1].bIsUsedMultipleTimes);

	Source.DataCrcs.Reset();
	Source.bCancelExecution = true;
	Task = FPCGGraphTask();
	Task.TaskInput.AddData(OriginalSource.TaggedData[1], OriginalSource.DataCrcs[1]);
	Task.Inputs.Emplace(1, Upstream, Downstream);
	Executor.BuildTaskInput(Task, ReadResults);
	TestEqual(TEXT("No CRC fabricated for source without CRCs"), Task.TaskInput.DataCrcs.Num(), 1);
	if (Task.TaskInput.DataCrcs.Num() != 1)
	{
		return false;
	}

	TestTrue(TEXT("Existing CRC not combined for missing source CRCs"), Task.TaskInput.DataCrcs[0] == OriginalSource.DataCrcs[1]);
	TestTrue(TEXT("Cancellation forwarded"), Task.TaskInput.bCancelExecution);

	Task = FPCGGraphTask();
	Task.Inputs.Emplace(1, FPCGPinProperties(TEXT("Missing")), Downstream);
	Executor.BuildTaskInput(Task, ReadResults);
	TestTrue(TEXT("Unconnected pin appends nothing"), Task.TaskInput.TaggedData.IsEmpty() && Task.TaskInput.DataCrcs.IsEmpty());

	// Verify every connection prefix so later appends cannot hide corruption of earlier inputs.
	Source = OriginalSource;
	FPCGDataCollection SecondSource = OriginalSource;
	for (int32 Index = 0; Index < SecondSource.TaggedData.Num(); ++Index)
	{
		UPCGPointArrayData* PointData = NewObject<UPCGPointArrayData>();
		TestNotNull(TEXT("Second source point data"), PointData);
		if (PointData == nullptr)
		{
			return false;
		}

		FPCGTaggedData& Datum = SecondSource.TaggedData[Index];
		Datum.Data = PointData;
		Datum.Tags.Reset();
		Datum.Tags.Add(FString::Printf(TEXT("SecondTag%d"), Index));
		Datum.OriginalIndex = 20 + Index;
		SecondSource.DataCrcs[Index] = FPCGCrc(200 + Index);
	}

	Executor.TaskOutputs.Add(2).DataCollection = SecondSource;
	Downstream.bAllowMultipleData = true;
	const FPCGPinProperties OtherDownstream(TEXT("Side"));
	TArray<FPCGGraphTaskInput> Connections;
	Connections.Emplace(1, Upstream, Downstream);
	Connections.Emplace(2, Upstream, OtherDownstream);
	Connections.Last().bIsUsedMultipleTimes = false;
	Connections.Emplace(1, FPCGPinProperties(TEXT("Other")), OtherDownstream);

	TArray<FPCGTaggedData> ExpectedData = {
		OriginalSource.TaggedData[0], OriginalSource.TaggedData[2],
		SecondSource.TaggedData[0], SecondSource.TaggedData[2], OriginalSource.TaggedData[1]
	};
	ExpectedData[0].Pin = ExpectedData[1].Pin = Downstream.Label;
	ExpectedData[2].Pin = ExpectedData[3].Pin = ExpectedData[4].Pin = OtherDownstream.Label;
	ExpectedData[0].bIsUsedMultipleTimes = ExpectedData[1].bIsUsedMultipleTimes = ExpectedData[4].bIsUsedMultipleTimes = true;
	TArray<FPCGCrc> ExpectedCrcs = { FPCGCrc(100), FPCGCrc(102), FPCGCrc(200), FPCGCrc(202), FPCGCrc(101) };
	for (int32 Index = 0; Index < ExpectedCrcs.Num(); ++Index)
	{
		ExpectedCrcs[Index].Combine(Index < 2 ? PinCrc : FCrc::StrCrc32(TEXT("Side")));
	}

	const int32 ExpectedCounts[] = { 2, 4, 5 };
	for (int32 ConnectionCount = 1; ConnectionCount <= Connections.Num(); ++ConnectionCount)
	{
		Task = FPCGGraphTask();
		Task.Inputs.Append(Connections.GetData(), ConnectionCount);
		ReadResults.Reset();
		Executor.BuildTaskInput(Task, ReadResults);
		const int32 ExpectedCount = ExpectedCounts[ConnectionCount - 1];
		TestEqual(TEXT("Multiple-source datum count"), Task.TaskInput.TaggedData.Num(), ExpectedCount);
		TestEqual(TEXT("Multiple-source CRC count"), Task.TaskInput.DataCrcs.Num(), ExpectedCount);
		if (Task.TaskInput.TaggedData.Num() != ExpectedCount || Task.TaskInput.DataCrcs.Num() != ExpectedCount)
		{
			return false;
		}

		for (int32 Index = 0; Index < ExpectedCount; ++Index)
		{
			const FString Description = FString::Printf(TEXT("After %d connections, datum %d"), ConnectionCount, Index);
			CheckTaggedDatum(Description, Task.TaskInput.TaggedData[Index], ExpectedData[Index]);
			TestTrue(Description + TEXT(" CRC"), Task.TaskInput.DataCrcs[Index] == ExpectedCrcs[Index]);
		}

		TestEqual(TEXT("Distinct predecessors marked read"), ReadResults.Num(), FMath::Min(ConnectionCount, 2));
		TestTrue(TEXT("First predecessor marked read"), ReadResults.Contains(1));
		TestEqual(TEXT("Second predecessor marked read when connected"), ReadResults.Contains(2), ConnectionCount >= 2);
		for (int32 SourceIndex = 0; SourceIndex < 2; ++SourceIndex)
		{
			const FPCGDataCollection& ActualSource = Executor.TaskOutputs.FindChecked(SourceIndex + 1).DataCollection;
			const FPCGDataCollection& ExpectedSource = SourceIndex == 0 ? OriginalSource : SecondSource;
			TestEqual(TEXT("Source datum count unchanged"), ActualSource.TaggedData.Num(), ExpectedSource.TaggedData.Num());
			if (ActualSource.TaggedData.Num() != ExpectedSource.TaggedData.Num())
			{
				return false;
			}

			for (int32 Index = 0; Index < ExpectedSource.TaggedData.Num(); ++Index)
			{
				CheckTaggedDatum(FString::Printf(TEXT("Source %d datum %d"), SourceIndex + 1, Index), ActualSource.TaggedData[Index], ExpectedSource.TaggedData[Index]);
			}

			TestTrue(TEXT("Source CRCs unchanged after multiple connections"), ActualSource.DataCrcs == ExpectedSource.DataCrcs);
		}
	}

	return true;
}

#endif // WITH_EDITOR
