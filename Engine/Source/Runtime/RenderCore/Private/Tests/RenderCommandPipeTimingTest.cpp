// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Each render command carries its own timing node, hanging off the producer half that ended at its enqueue and nested inside the consumer when it runs.
// Drives UE::RenderCommandPipe::FCommandList directly, not via ENQUEUE_RENDER_COMMAND: under -nullrhi the pipe mode is None and the dispatcher never touches a command list.
//   UnrealEditor-Cmd.exe <stub>.uproject -nullrhi -ExecCmds="Automation RunTests RenderCore.RenderCommandPipe;Quit"

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/MemStack.h"
#include "RenderingThread.h"
#include "Tasks/Task.h"
#include "Tasks/TaskPrivate.h"
#include "Tasks/TaskTiming.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_TASK_TIMING_ENABLE

namespace UE::RenderCommandPipe::TimingTests
{
	using namespace UE::Tasks;
	using namespace UE::Tasks::Timing;

	DECLARE_RENDER_COMMAND_TAG(FTimingTestTag, RenderCommandPipeTimingTest);

	// The running task's node; every launch made from inside it, and every nested end, moves it on.
	static FNodeHandle CurrentHandle()
	{
		return UE::Tasks::Private::GetCurrentTask()->GetTimingHandle();
	}

	// Polled, not waited: a Wait here could pull the task onto the game thread and change the graph.
	static bool WaitCompleted(FTask const& Task, double TimeoutSeconds)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Task.IsCompleted())
		{
			if (FPlatformTime::Seconds() > Deadline)
			{
				return false;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return true;
	}

	static bool HasEdgeBetween(FDecodedFrame const& Decoded, int32 TargetNode, int32 SourceNode, EOp Op)
	{
		if (TargetNode == INDEX_NONE || SourceNode == INDEX_NONE)
		{
			return false;
		}

		for (uint32 At = Decoded.EdgeOffsets[TargetNode]; At < Decoded.EdgeOffsets[TargetNode + 1]; ++At)
		{
			if (Decoded.EdgeOp[At] == uint8(Op) && Decoded.EdgeSources[At] == uint32(SourceNode))
			{
				return true;
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderCommandPipeTimingTest, "RenderCore.RenderCommandPipe.PerCommandTimingNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderCommandPipeTimingTest::RunTest(const FString&)
{
	using namespace UE::RenderCommandPipe::TimingTests;
	using namespace UE::Tasks;
	using namespace UE::Tasks::Timing;

	if (!GetFrameSerial().IsSet())
	{
		AddError(TEXT("no timing frame is open on the game thread"));
		return false;
	}

	constexpr int32 NumCommands = 3;
	FMemStackBase Allocator(FMemStackBase::EPageSize::Large);
	UE::RenderCommandPipe::FCommandList CommandList(Allocator);

	FNodeHandle Producer[NumCommands + 1];
	uint64 Enqueued[NumCommands + 1] = {};
	uint64 Body[NumCommands] = {};
	FNodeHandle ConsumerBefore, ConsumerAfter;

	FTask ProducerTask = Launch(UE_SOURCE_LOCATION, [&]
	{
		// The first use of the tag and of a command list moves the handle, so take it here, outside the measured enqueues.
		{
			FMemStackBase WarmAllocator;
			UE::RenderCommandPipe::FCommandList Warm(WarmAllocator);
			Warm.Enqueue<FTimingTestTag>(TUniqueFunction<void()>([] {}));
			Warm.Close();
			Warm.ConsumeCommands([](FRenderCommandFunctionVariant&& Function, const FRenderCommandTag&)
			{
				Function.Get<TUniqueFunction<void()>>()();
			});
		}

		for (int32 K = 0; K < NumCommands; ++K)
		{
			Producer[K] = CurrentHandle();
			Enqueued[K] = FPlatformTime::Cycles64();
			CommandList.Enqueue<FTimingTestTag>(TUniqueFunction<void()>([&Body, K] { Body[K] = FPlatformTime::Cycles64(); }));
		}
		Producer[NumCommands] = CurrentHandle();
		Enqueued[NumCommands] = FPlatformTime::Cycles64();
	});

	// Launched only once the producer is done, so the consumer's own launch falls outside every enqueue window below.
	if (!WaitCompleted(ProducerTask, 10.0))
	{
		AddError(TEXT("the producer task did not complete"));
		return false;
	}

	FTask ConsumerTask = Launch(UE_SOURCE_LOCATION, [&]
	{
		ConsumerBefore = CurrentHandle();
		CommandList.Close();
		CommandList.ConsumeCommands([](FRenderCommandFunctionVariant&& Function, const FRenderCommandTag&)
		{
			Function.Get<TUniqueFunction<void()>>()();
		});
		ConsumerAfter = CurrentHandle();
	});

	if (!WaitCompleted(ConsumerTask, 10.0))
	{
		AddError(TEXT("the consumer task did not complete"));
		return false;
	}

	FDecodedFrame Decoded;
	if (!DecodeFrame(Producer[0].GetFrameSerial(), Decoded))
	{
		AddError(TEXT("the frame the tasks ran in could not be decoded"));
		return false;
	}

	// Each enqueue splits the producer, so the half a command hangs off ends at that enqueue.
	int32 Splits = 0;
	for (int32 K = 0; K < NumCommands; ++K)
	{
		Splits += Producer[K] != Producer[K + 1] ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("every enqueue splits the producer's node (%d of %d did)"), Splits, NumCommands), Splits >= NumCommands);

	// The command's node brackets its body and was launched by a producer half ending inside its enqueue window, inclusive since an enqueue can fit in one tick.
	// Matched by time rather than handle identity, so an unrelated split of the producer cannot fail it.
	int32 CommandNode[NumCommands];
	for (int32 K = 0; K < NumCommands; ++K)
	{
		const int32 NotFrom = Decoded.Resolve(Producer[K + 1]);

		CommandNode[K] = INDEX_NONE;
		for (int32 Node = 0; Node < Decoded.NumNodes() && CommandNode[K] == INDEX_NONE; ++Node)
		{
			if (Node == NotFrom || Decoded.StartCycles[Node] > Body[K] || Body[K] > Decoded.EndCycles[Node])
			{
				continue;
			}
			for (uint32 At = Decoded.EdgeOffsets[Node]; At < Decoded.EdgeOffsets[Node + 1]; ++At)
			{
				const uint64 LaunchedAt = Decoded.EndCycles[Decoded.EdgeSources[At]];
				if (Decoded.EdgeOp[At] == uint8(EOp::Launch) && Enqueued[K] <= LaunchedAt && LaunchedAt <= Enqueued[K + 1])
				{
					CommandNode[K] = Node;
					break;
				}
			}
		}

		TestTrue(FString::Printf(TEXT("command %d has a node launched during its enqueue that ran its body"), K), CommandNode[K] != INDEX_NONE);
		if (CommandNode[K] != INDEX_NONE)
		{
			TestFalse(FString::Printf(TEXT("command %d does not depend on the producer's later work"), K), Decoded.GetPrerequisites(CommandNode[K]).Contains(uint32(NotFrom)));
		}
	}

	TestNotEqual(TEXT("consuming the commands splits the consumer's node"), ConsumerBefore.GetValue(), ConsumerAfter.GetValue());

	if (CommandNode[0] != INDEX_NONE)
	{
		TestTrue(TEXT("the first command nests inside the consumer's node"), HasEdgeBetween(Decoded, CommandNode[0], Decoded.Resolve(ConsumerBefore), EOp::StartExisting));
	}
	if (CommandNode[NumCommands - 1] != INDEX_NONE)
	{
		TestTrue(TEXT("the consumer resumes after the last command"), HasEdgeBetween(Decoded, Decoded.Resolve(ConsumerAfter), CommandNode[NumCommands - 1], EOp::EndTop));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_TASK_TIMING_ENABLE
