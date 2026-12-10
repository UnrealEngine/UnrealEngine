// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeUtils.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Landscape
{
	static FString RecordAndFlushRDGRecorderTestCommands()
	{
		FString ExecutionOrder;
		FString* ExecutionOrderPtr = &ExecutionOrder;

		FRDGBuilderRecorder Recorder;
		Recorder.StartRecording();

		Recorder.EnqueueRDGCommand([ExecutionOrderPtr](FRDGBuilder& GraphBuilder)
		{
			GraphBuilder.AddPass(RDG_EVENT_NAME("RDGRecorderTest.A"), ERDGPassFlags::NeverCull, [ExecutionOrderPtr](FRDGAsyncTask, FRHICommandList&)
			{
				ExecutionOrderPtr->Append(TEXT("A"));
			});
		});

		Recorder.EnqueueRenderCommand([ExecutionOrderPtr](FRHICommandList&)
		{
			ExecutionOrderPtr->Append(TEXT("B"));
		});

		Recorder.EnqueueRDGCommand([ExecutionOrderPtr](FRDGBuilder& GraphBuilder)
		{
			GraphBuilder.AddPass(RDG_EVENT_NAME("RDGRecorderTest.C"), ERDGPassFlags::NeverCull, [ExecutionOrderPtr](FRDGAsyncTask, FRHICommandList&)
			{
				ExecutionOrderPtr->Append(TEXT("C"));
			});
		});

		Recorder.StopRecordingAndFlush(RDG_EVENT_NAME("RDGRecorderTest"));
		FlushRenderingCommands();

		return ExecutionOrder;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeRDGRecorderRecordingOrderTest,
	"System.Landscape.RDGRecorder.RecordingOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLandscapeRDGRecorderRecordingOrderTest::RunTest(const FString& Parameters)
{
	const FString ExecutionOrder = UE::Landscape::RecordAndFlushRDGRecorderTestCommands();

	TestEqual(TEXT("RecordingOrder"), ExecutionOrder, FString(TEXT("ABC")));

	return true;
}

#endif
