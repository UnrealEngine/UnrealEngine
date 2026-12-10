// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphPrivate.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

#if WITH_DEV_AUTOMATION_TESTS && RDG_STATS

namespace
{
	struct FExternalAccessStatDelta
	{
		int32 Resources = 0;
		int32 Passes = 0;
	};

	FExternalAccessStatDelta ExecuteExternalAccessCase(FRHICommandListImmediate& RHICmdList, bool bReturnToInternalAccess)
	{
		const int32 ResourcesBefore = GRDGStatExternalAccessResourceCount;
		const int32 PassesBefore = GRDGStatExternalAccessPassCount;

		{
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32)), TEXT("ExternalAccessStatTest"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer), 0u);
			ConvertToExternalAccessBuffer(GraphBuilder, Buffer, ERHIAccess::SRVCompute);

			if (bReturnToInternalAccess)
			{
				// Adding a pass flushes the queue, so the internal transition removes an active external access resource.
				FRDGBufferRef FlushBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32)), TEXT("ExternalAccessStatFlush"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(FlushBuffer), 0u);
				GraphBuilder.UseInternalAccessMode(Buffer);
			}

			GraphBuilder.Execute();
		}

		return { GRDGStatExternalAccessResourceCount - ResourcesBefore, GRDGStatExternalAccessPassCount - PassesBefore };
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphExternalAccessStatTest,
	"System.RenderCore.RDG.ExternalAccessStats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphExternalAccessStatTest::RunTest(const FString& Parameters)
{
	FExternalAccessStatDelta ExternalDelta;
	FExternalAccessStatDelta InternalDelta;

	ENQUEUE_RENDER_COMMAND(TestExternalAccessStats)([&ExternalDelta, &InternalDelta](FRHICommandListImmediate& RHICmdList)
	{
		const bool bStayExternal = false;
		const bool bReturnToInternal = true;
		ExternalDelta = ExecuteExternalAccessCase(RHICmdList, bStayExternal);
		InternalDelta = ExecuteExternalAccessCase(RHICmdList, bReturnToInternal);
	});
	FlushRenderingCommands();

	TestEqual(TEXT("External.Resources"), ExternalDelta.Resources, 1);
	TestEqual(TEXT("External.Passes"), ExternalDelta.Passes, 1);
	TestEqual(TEXT("Internal.Resources"), InternalDelta.Resources, 0);
	TestEqual(TEXT("Internal.Passes"), InternalDelta.Passes, 2);
	return true;
}

#endif
