// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RenderCommandFence.h"
#include "Rendering/RenderCommandPipes.h"
#include "RenderingThread.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderCommandPipeRenderThreadEnqueueOrderTest,
	"System.Engine.Rendering.RenderCommandPipe.RenderThreadEnqueueOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRenderCommandPipeRenderThreadEnqueueOrderTest::RunTest(const FString& Parameters)
{
	FRenderCommandPipe& Pipe = UE::RenderCommandPipe::SkeletalMesh;
	FRenderCommandPipe* const Pipes[] = { &Pipe };
	UE::RenderCommandPipe::StopRecording(Pipes);

	FRenderCommandPipeBitArray PipeBits(false, UE::RenderCommandPipe::GetPipes().Num());
	PipeBits[Pipe.GetIndex()] = true;

	int32 NumSteps = 0;
	int32 ListCommandStep = INDEX_NONE;
	int32 DirectCommandStep = INDEX_NONE;
	int32 DirectCommandWithoutCommandListStep = INDEX_NONE;
	int32 RenderThreadCommandEndStep = INDEX_NONE;

	// Recording the start into the same list makes the render thread run the command between two replays of the pipe, after the game thread opened the next recording.
	FRenderCommandList* CommandList = FRenderCommandList::Create();
	{
		FRenderCommandList::FRecordScope RecordScope(CommandList, FRenderCommandList::EStopRecordingAction::Close);

		ENQUEUE_RENDER_COMMAND(RenderCommandPipeTest_RenderThread)([&](FRHICommandListImmediate&)
		{
			FRenderCommandList* RenderThreadCommandList = FRenderCommandList::Create();
			{
				FRenderCommandList::FRecordScope RenderThreadRecordScope(RenderThreadCommandList, FRenderCommandList::EStopRecordingAction::Close);

				ENQUEUE_RENDER_COMMAND(RenderCommandPipeTest_List)(Pipe, [&](FRHICommandList&)
				{
					ListCommandStep = NumSteps++;
				});
			}

			FRenderCommandDispatcher::Submit(RenderThreadCommandList);

			ENQUEUE_RENDER_COMMAND(RenderCommandPipeTest_Direct)(Pipe, [&](FRHICommandList&)
			{
				DirectCommandStep = NumSteps++;
			});

			ENQUEUE_RENDER_COMMAND(RenderCommandPipeTest_DirectWithoutCommandList)(Pipe, [&]()
			{
				DirectCommandWithoutCommandListStep = NumSteps++;
			});

			RenderThreadCommandEndStep = NumSteps++;
		});

		UE::RenderCommandPipe::StartRecording(PipeBits);
	}

	const bool bIsPipeRecording = Pipe.IsRecording();
	FRenderCommandDispatcher::Submit(CommandList);

	// Flushing stops the recording, so the game thread keeps it open until the render thread command has run.
	FRenderCommandFence RenderThreadCommandFence;
	RenderThreadCommandFence.BeginFence();
	RenderThreadCommandFence.Wait();
	FlushRenderingCommands();

	if (!bIsPipeRecording)
	{
		AddInfo(TEXT("Skipped: needs threaded rendering with the SkeletalMesh render command pipe enabled."));
		return true;
	}

	TestEqual(TEXT("A command list submitted from the render thread runs first"), ListCommandStep, 0);
	TestEqual(TEXT("A direct command enqueued from the render thread runs after the earlier command list"), DirectCommandStep, 1);
	TestEqual(TEXT("A direct command without an RHI command list runs next"), DirectCommandWithoutCommandListStep, 2);
	TestEqual(TEXT("All run before the enqueuing render thread command returns"), RenderThreadCommandEndStep, 3);
	return true;
}

#endif
