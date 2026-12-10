// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraGpuReadbackManager.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIUtilities.h"

namespace NiagaraGpuReadbackManagerTests
{
	constexpr int32 NumSourceValues = 8;
	constexpr int32 FirstReadValue = 2;
	constexpr int32 NumReadValues = 3;

	uint32 SourceValue(int32 Index)
	{
		return 0x1000u + 0x11u * uint32(Index);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGpuReadbackManagerRDGOverloadTest, "Niagara.Runtime.GpuReadbackManager.RDGOverload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

/**
 * Contract: EnqueueReadbacks(FRDGBuilder&, ...) copies the requested range of a non graph buffer inside a pass of the graph,
 * between the given transitions. The readback is not delivered before the graph executes, and WaitCompletion delivers it
 * exactly once with the requested bytes, also when the graph records its passes on worker tasks. Catches a readback delivered
 * before the graph executes or before its copy is recorded, a wrong offset, or a callback that runs twice.
 */
bool FNiagaraGpuReadbackManagerRDGOverloadTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraGpuReadbackManagerTests;

	struct FResult
	{
		int32 NumCallbacksBeforeExecute = INDEX_NONE;
		int32 NumCallbacks = 0;
		int32 NumBuffers = 0;
		uint32 NumBytes = 0;
		TArray<uint32> Values;
	};
	FResult Result;

	ENQUEUE_RENDER_COMMAND(NiagaraGpuReadbackManagerRDGOverloadTest)(
		[&Result](FRHICommandListImmediate& RHICmdList)
		{
			FReadBuffer SourceBuffer;
			SourceBuffer.InitializeWithData(RHICmdList, TEXT("NiagaraTestReadbackSource"), sizeof(uint32), NumSourceValues, PF_R32_UINT, BUF_SourceCopy,
				[](FRHIBufferInitializer& Initializer)
				{
					TArrayView<uint32> Values = Initializer.GetWriteView<uint32>();
					for (int32 Index = 0; Index < Values.Num(); ++Index)
					{
						Values[Index] = SourceValue(Index);
					}
				});

			const FNiagaraGpuReadbackManager::FBufferRequest Request(SourceBuffer.Buffer, FirstReadValue * sizeof(uint32), NumReadValues * sizeof(uint32));
			const FRHITransitionInfo TransitionBefore(SourceBuffer.Buffer, ERHIAccess::SRVMask, ERHIAccess::CopySrc);
			const FRHITransitionInfo TransitionAfter(SourceBuffer.Buffer, ERHIAccess::CopySrc, ERHIAccess::SRVMask);

			FNiagaraGpuReadbackManager Manager;
			{
				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("NiagaraGpuReadbackManagerRDGOverloadTest"), ERDGBuilderFlags::Parallel);
				Manager.EnqueueReadbacks(
					GraphBuilder,
					RDG_EVENT_NAME("NiagaraTestReadback"),
					MakeArrayView(&Request, 1),
					MakeArrayView(&TransitionBefore, 1),
					MakeArrayView(&TransitionAfter, 1),
					[&Result](TConstArrayView<TPair<void*, uint32>> ReadbackData)
					{
						++Result.NumCallbacks;
						Result.NumBuffers = ReadbackData.Num();
						if (ReadbackData.Num() > 0 && ReadbackData[0].Key != nullptr)
						{
							Result.NumBytes = ReadbackData[0].Value;
							Result.Values.Append(static_cast<const uint32*>(ReadbackData[0].Key), ReadbackData[0].Value / sizeof(uint32));
						}
					}
				);

				Manager.WaitCompletion(RHICmdList);
				Result.NumCallbacksBeforeExecute = Result.NumCallbacks;

				GraphBuilder.Execute();
			}

			Manager.WaitCompletion(RHICmdList);
			SourceBuffer.Release();
		});
	FlushRenderingCommands();

	TestEqual(TEXT("No callback before the graph executes"), Result.NumCallbacksBeforeExecute, 0);
	if (!TestEqual(TEXT("WaitCompletion delivers the readback exactly once"), Result.NumCallbacks, 1))
	{
		return true;
	}

	TestEqual(TEXT("Callback receives one buffer"), Result.NumBuffers, 1);
	TestEqual(TEXT("Callback receives the requested size"), Result.NumBytes, uint32(NumReadValues * sizeof(uint32)));
	if (!TestEqual(TEXT("Callback receives every requested value"), Result.Values.Num(), NumReadValues))
	{
		return true;
	}

	for (int32 Index = 0; Index < NumReadValues; ++Index)
	{
		TestEqual(FString::Printf(TEXT("Value %d comes from the requested offset"), Index), Result.Values[Index], SourceValue(FirstReadValue + Index));
	}

	return true;
}

#endif
