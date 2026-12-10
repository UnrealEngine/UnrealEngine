// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RDG::CopyBufferTests
{
	BEGIN_SHADER_PARAMETER_STRUCT(FCopyBufferRegionParameters, )
		RDG_BUFFER_ACCESS(Source, ERHIAccess::CopySrc)
		RDG_BUFFER_ACCESS(Destination, ERHIAccess::CopyDest)
	END_SHADER_PARAMETER_STRUCT()

	enum class ECopyOperation
	{
		BufferRegion,
		StagingBuffer
	};

	constexpr uint32 SourceOffsetInBytes = 48;
	constexpr uint32 DestinationOffsetInBytes = 80;
	constexpr uint32 DestinationTailInBytes = 64;
	constexpr uint32 SentinelValue = 0xcdcdcdcd;

	struct FCopyResult
	{
		ERHIPipeline Pipeline = ERHIPipeline::Graphics;
		uint32 NumMismatches = 0;
		uint32 FirstMismatchWordIndex = 0;
		uint32 FirstMismatchExpected = 0;
		uint32 FirstMismatchActual = 0;
	};

	uint32 GetPatternValue(uint32 WordIndex)
	{
		return WordIndex * 2654435761u + 0x9e3779b9u;
	}

	/**
	 * Copies NumBytes of a patterned source buffer on the graphics or async compute pipe and compares the result word by word.
	 * Buffer region copies land at an offset inside a sentinel-filled destination, so writes outside the region are caught too.
	 */
	FCopyResult ExecuteCopy(FRHICommandListImmediate& RHICmdList, ECopyOperation Operation, bool bAsyncCompute, uint32 NumBytes)
	{
		const bool bBufferRegion = Operation == ECopyOperation::BufferRegion;
		const uint32 NumSourceBytes = SourceOffsetInBytes + NumBytes;
		const uint32 NumReadbackBytes = bBufferRegion ? DestinationOffsetInBytes + NumBytes + DestinationTailInBytes : NumBytes;

		FRHIGPUBufferReadback Readback(TEXT("CopyBufferTest"));
		FCopyResult Result;

		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("CopyBufferTest"));

			FRDGBufferDesc SourceDesc = FRDGBufferDesc::CreateByteAddressDesc(NumSourceBytes);
			SourceDesc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBufferRef Source = GraphBuilder.CreateBuffer(SourceDesc, TEXT("CopyBufferTest.Source"));

			const uint32 NumSourceWords = NumSourceBytes / sizeof(uint32);
			uint32* SourceData = GraphBuilder.AllocPODArray<uint32>(NumSourceWords);

			for (uint32 WordIndex = 0; WordIndex < NumSourceWords; ++WordIndex)
			{
				SourceData[WordIndex] = GetPatternValue(WordIndex);
			}

			GraphBuilder.QueueBufferUpload(Source, SourceData, NumSourceBytes, ERDGInitialDataFlags::NoCopy);

			FRDGPassRef CopyPass = nullptr;

			if (bBufferRegion)
			{
				FRDGBufferDesc DestinationDesc = FRDGBufferDesc::CreateByteAddressDesc(NumReadbackBytes);
				DestinationDesc.Usage |= EBufferUsageFlags::SourceCopy;
				FRDGBufferRef Destination = GraphBuilder.CreateBuffer(DestinationDesc, TEXT("CopyBufferTest.Destination"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Destination), SentinelValue);

				FCopyBufferRegionParameters* PassParameters = GraphBuilder.AllocParameters<FCopyBufferRegionParameters>();
				PassParameters->Source = Source;
				PassParameters->Destination = Destination;

				const ERDGPassFlags PassFlags = bAsyncCompute ? ERDGPassFlags::Copy | ERDGPassFlags::AsyncCompute : ERDGPassFlags::Copy;

				CopyPass = GraphBuilder.AddPass(RDG_EVENT_NAME("CopyBufferRegion(%u bytes)", NumBytes), PassParameters, PassFlags,
					[PassParameters, NumBytes](FRDGAsyncTask, FRHIComputeCommandList& PassCmdList)
					{
						PassCmdList.CopyBufferRegion(PassParameters->Destination->GetRHI(), DestinationOffsetInBytes, PassParameters->Source->GetRHI(), SourceOffsetInBytes, NumBytes);
					});

				AddEnqueueCopyPass(GraphBuilder, &Readback, Destination, NumReadbackBytes);
			}
			else
			{
				FReadbackBufferParameters* PassParameters = GraphBuilder.AllocParameters<FReadbackBufferParameters>();
				PassParameters->Buffer = Source;

				const ERDGPassFlags PassFlags = bAsyncCompute ? ERDGPassFlags::Readback | ERDGPassFlags::AsyncCompute : ERDGPassFlags::Readback;

				CopyPass = GraphBuilder.AddPass(RDG_EVENT_NAME("CopyToStagingBuffer(%u bytes)", NumBytes), PassParameters, PassFlags,
					[&Readback, Source, NumBytes](FRDGAsyncTask, FRHIComputeCommandList& PassCmdList)
					{
						Readback.EnqueueCopy(PassCmdList, Source->GetRHI(), NumBytes);
					});
			}

			Result.Pipeline = CopyPass->GetPipeline();
			GraphBuilder.Execute();
		}

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		const uint32* ReadbackData = static_cast<const uint32*>(Readback.Lock(NumReadbackBytes));
		const uint32 NumReadbackWords = NumReadbackBytes / sizeof(uint32);
		const uint32 FirstCopiedWordIndex = bBufferRegion ? DestinationOffsetInBytes / sizeof(uint32) : 0;
		const uint32 EndCopiedWordIndex = FirstCopiedWordIndex + NumBytes / sizeof(uint32);
		const uint32 FirstSourceWordIndex = bBufferRegion ? SourceOffsetInBytes / sizeof(uint32) : 0;

		for (uint32 WordIndex = 0; WordIndex < NumReadbackWords; ++WordIndex)
		{
			const bool bCopiedWord = WordIndex >= FirstCopiedWordIndex && WordIndex < EndCopiedWordIndex;
			const uint32 Expected = bCopiedWord ? GetPatternValue(FirstSourceWordIndex + WordIndex - FirstCopiedWordIndex) : SentinelValue;

			if (ReadbackData[WordIndex] == Expected)
			{
				continue;
			}

			if (Result.NumMismatches == 0)
			{
				Result.FirstMismatchWordIndex = WordIndex;
				Result.FirstMismatchExpected = Expected;
				Result.FirstMismatchActual = ReadbackData[WordIndex];
			}

			++Result.NumMismatches;
		}

		Readback.Unlock();
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphCopyBufferTest,
	"System.RenderCore.RDG.CopyBuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FRenderGraphCopyBufferTest::RunTest(const FString& Parameters)
{
	using namespace UE::RDG::CopyBufferTests;

	/**
	 * Sizes cover small and large copies, sizes aligned and unaligned to 1 KiB and 2 KiB,
	 * and exact multiples of a 2 MiB - 4 byte DMA transfer limit.
	 */
	constexpr uint32 DmaChunkLimitInBytes = 0x1ffffc;
	const uint32 SizesInBytes[] =
	{
		4,
		1028,
		1024,
		2048,
		64 * 1024 + 4,
		512 * 1024,
		512 * 1024 + 1024,
		DmaChunkLimitInBytes,
		2 * DmaChunkLimitInBytes,
		2 * DmaChunkLimitInBytes + 4,
		4 * 1024 * 1024
	};

	for (const ECopyOperation Operation : { ECopyOperation::BufferRegion, ECopyOperation::StagingBuffer })
	{
		for (const bool bAsyncCompute : { false, true })
		{
			for (const uint32 NumBytes : SizesInBytes)
			{
				FCopyResult Result;

				ENQUEUE_RENDER_COMMAND(CopyBufferTest)([&Result, Operation, bAsyncCompute, NumBytes](FRHICommandListImmediate& RHICmdList)
				{
					Result = ExecuteCopy(RHICmdList, Operation, bAsyncCompute, NumBytes);
				});
				FlushRenderingCommands();

				const FString CaseName = FString::Printf(TEXT("%s.%s.%u"),
					Operation == ECopyOperation::BufferRegion ? TEXT("BufferRegion") : TEXT("StagingBuffer"),
					Result.Pipeline == ERHIPipeline::AsyncCompute ? TEXT("AsyncCompute") : TEXT("Graphics"),
					NumBytes);

				if (Result.NumMismatches > 0)
				{
					AddError(FString::Printf(TEXT("%s: %u mismatched words, first at word %u: expected 0x%08x, got 0x%08x"),
						*CaseName, Result.NumMismatches, Result.FirstMismatchWordIndex, Result.FirstMismatchExpected, Result.FirstMismatchActual));
				}
				else
				{
					AddInfo(CaseName + TEXT(": OK"));
				}
			}
		}
	}

	return true;
}

#endif
