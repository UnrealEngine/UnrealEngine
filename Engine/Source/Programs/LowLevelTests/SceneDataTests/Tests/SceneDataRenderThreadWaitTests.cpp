// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"
#include "SceneDataTestFixture.h"
#include "Tasks/Task.h"

// The writer waits on a gate that another thread opens after a delay, so the render-thread read is already blocked when the gate opens; a read that does not wait sees the value from before the writer.

TEST_CASE("SceneData::Tasks::RenderThreadReadWaitsForTheWriterBehindAReader", "[SceneData][Tasks]")
{
	using namespace SceneData;
	using namespace SceneData::Tests;

	if (!CanRunTasksAsync())
	{
		return;
	}
	FForceParallelTasksScope ForceParallelTasks;
	FTestDomain Domain;
	FTestManager Manager(Domain.LifetimeDomain);
	FTestManager::TDataArrayDirect<int32> Values(Manager);

	Manager.BeginPreUpdate();
	Manager.EndPreUpdate();
	Manager.UnlockAllocations();
	const FTestId Id = Manager.Allocate(0);
	Manager.LockAllocations();
	Values.Set(Id, 1);

	UE::Tasks::FTaskEvent Gate(TEXT("SceneDataTests.Gate"));
	int32 ValueInView = 0;
	{
		FSyncScope SyncScope(Domain.DependencyManager);

		auto WriteParams = Manager.MakeParameters().Write(Values);
		AddProcessingTask(WriteParams, FOptionalTaskArgs { .Prerequisites = { MakeGatedTask(Gate) }, .DebugName = TEXT("SceneDataTests.Write") },
			[&Values, Id]()
			{
				Values.Set(Id, 2);
			});

		// Ordered after the writer, and leaves the array in the Read state while the writer is held back.
		auto ReadParams = Manager.MakeParameters().Read(Values);
		AddProcessingTask(ReadParams, FOptionalTaskArgs { .DebugName = TEXT("SceneDataTests.Read") },
			[&Values, Id]()
			{
				(void)Values[Id];
			});

		UE::Tasks::FTask OpenGate = TriggerGateLater(Gate);
		{
			const auto View = Values.GetReadView();
			ValueInView = View[Id];
		}
		OpenGate.Wait();
		Manager.EndUpdate();
	}
	CHECK(ValueInView == 2);
}
