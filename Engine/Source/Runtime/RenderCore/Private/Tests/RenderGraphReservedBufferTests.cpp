// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RHIGlobals.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_SHADER_PARAMETER_STRUCT(FReservedBufferReadParameters, )
	RDG_BUFFER_ACCESS(Buffer, ERHIAccess::SRVCompute)
	RDG_BUFFER_ACCESS(UnusedOutput, ERHIAccess::UAVCompute)
END_SHADER_PARAMETER_STRUCT()

namespace
{
	constexpr uint32 ExpectedValue = 0x12345678;
	struct FReservedBufferCommitTestCase
	{
		const TCHAR* Name;
		bool bReadInNextGraph;
		bool bQueueNewerCommit;
		bool bCommitAfterLiveUse = false;
		bool bExternalAccess = false;
		uint32 Value = 0;
		bool bCulledPassExecuted = false;
		bool bFixedCommitAfterRead = false;
		bool bFixedCommitBeforeCommit = false;
		bool bCommitTwice = false;
	};

	void ExecuteReservedBufferCommitCase(FRHICommandListImmediate& RHICmdList, FReservedBufferCommitTestCase& TestCase, int32 ExtraBufferCount, bool bDeferredSize)
	{
		const ERDGBuilderFlags BuilderFlags = ExtraBufferCount == 0 ? ERDGBuilderFlags::None : ERDGBuilderFlags::ParallelSetup | ERDGBuilderFlags::ParallelCompile;
		constexpr uint32 BufferSize = 64 * 1024;
		const uint32 CommitSize = TestCase.bQueueNewerCommit ? 2 * BufferSize : BufferSize;
		FRDGBufferDesc Desc = FRDGBufferDesc::CreateByteAddressDesc(CommitSize);
		Desc.Usage |= EBufferUsageFlags::ReservedResource | EBufferUsageFlags::SourceCopy;
		// Pool reuse can retain committed pages and hide a missing commit, including on test reruns.
		const FRHIBufferCreateDesc CreateDesc = FRHIBufferCreateDesc::Create(TEXT("ReservedBufferCommitTest"), Desc.GetSize(), Desc.BytesPerElement, Desc.Usage)
			.SetInitialState(RHIGetDefaultResourceState(Desc.Usage, false));
		TRefCountPtr<FRHIBuffer> BufferRHI = RHICmdList.CreateBuffer(CreateDesc);
		TRefCountPtr<FRDGPooledBuffer> PooledBuffer = new FRDGPooledBuffer(RHICmdList, MoveTemp(BufferRHI), Desc, Desc.NumElements, TEXT("ReservedBufferCommitTest"));
		FRHIGPUBufferReadback Readback(TEXT("ReservedBufferCommitTest"));

		auto AddReadback = [&Readback, CommitSize](FRDGBuilder& GraphBuilder, FRDGBufferRef Buffer)
		{
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer), ExpectedValue);
			AddEnqueueCopyPass(GraphBuilder, &Readback, Buffer, CommitSize);
		};

		{
			FRDGBuilder GraphBuilder(RHICmdList, {}, BuilderFlags);

			// Deferred sizes are only known once recording is done: a callback evaluated earlier commits nothing.
			bool bRecorded = false;
			const auto QueueCommit = [&GraphBuilder, &bRecorded, bDeferredSize](FRDGBufferRef Buffer, uint64 Size)
			{
				if (bDeferredSize)
				{
					GraphBuilder.QueueCommitReservedBuffer(Buffer, [&bRecorded, Size]() { return bRecorded ? Size : uint64(0); });
				}
				else
				{
					GraphBuilder.QueueCommitReservedBuffer(Buffer, Size);
				}
			};

			for (int32 BufferIndex = 0; BufferIndex < ExtraBufferCount; ++BufferIndex)
			{
				GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32)), TEXT("UnusedParallelCompileBuffer"));
			}
			FRDGBufferRef Buffer = GraphBuilder.RegisterExternalBuffer(PooledBuffer);
			if (TestCase.bCommitAfterLiveUse)
			{
				// The last live access matches the epilogue, so the recovered commit alone must cause a transition.
				FReservedBufferReadParameters* LiveParameters = GraphBuilder.AllocParameters<FReservedBufferReadParameters>();
				LiveParameters->Buffer = Buffer;
				GraphBuilder.AddPass(RDG_EVENT_NAME("LiveReservedBufferRead"), LiveParameters, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
					[](FRDGAsyncTask, FRHICommandList&) {});
				GraphBuilder.SetBufferAccessFinal(Buffer, ERHIAccess::SRVCompute);
			}
			// Commits queued back to back supersede each other, so the surviving one still has to land.
			if (TestCase.bFixedCommitBeforeCommit)
			{
				GraphBuilder.QueueCommitReservedBuffer(Buffer, BufferSize);
			}

			if (TestCase.bCommitTwice)
			{
				QueueCommit(Buffer, BufferSize);
			}

			QueueCommit(Buffer, BufferSize);
			FReservedBufferReadParameters* PassParameters = GraphBuilder.AllocParameters<FReservedBufferReadParameters>();
			PassParameters->Buffer = Buffer;
			PassParameters->UnusedOutput = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32)), TEXT("UnusedOutput"));
			GraphBuilder.AddPass(RDG_EVENT_NAME("UnusedReservedBufferRead"), PassParameters, ERDGPassFlags::Compute,
				[&TestCase](FRDGAsyncTask, FRHICommandList&)
				{
					TestCase.bCulledPassExecuted = true;
				});

			if (TestCase.bQueueNewerCommit)
			{
				QueueCommit(Buffer, CommitSize);
			}
			if (TestCase.bExternalAccess)
			{
				GraphBuilder.UseExternalAccessMode(Buffer, ERHIAccess::SRVCompute);
			}
			if (!TestCase.bReadInNextGraph)
			{
				AddReadback(GraphBuilder, Buffer);
			}

			if (TestCase.bFixedCommitAfterRead)
			{
				// The earlier commit still has to land before the read, although the committed size already matches it.
				GraphBuilder.QueueCommitReservedBuffer(Buffer, CommitSize);
			}

			bRecorded = true;
			GraphBuilder.Execute();
		}

		if (TestCase.bReadInNextGraph)
		{
			// Reusing the buffer must not require repeating the previous graph's commit.
			FRDGBuilder GraphBuilder(RHICmdList, {}, BuilderFlags);
			AddReadback(GraphBuilder, GraphBuilder.RegisterExternalBuffer(PooledBuffer));
			GraphBuilder.Execute();
		}

		RHICmdList.SubmitAndBlockUntilGPUIdle();
		const uint32* Data = static_cast<const uint32*>(Readback.Lock(CommitSize));
		TestCase.Value = Data[CommitSize / sizeof(uint32) - 1];
		Readback.Unlock();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphReservedBufferCommitTest,
	"System.RenderCore.RDG.ReservedBufferCommitSurvivesCulling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphReservedBufferCommitTest::RunTest(const FString& Parameters)
{
	if (!GRHIGlobals.ReservedResources.Supported)
	{
		AddInfo(TEXT("Reserved resources are not supported by this RHI."));
		return true;
	}
	if (FRDGBuilder::IsImmediateMode())
	{
		AddInfo(TEXT("Skipping reserved buffer culling regression in RDG immediate mode: passes execute before culling."));
		return true;
	}

	IConsoleVariable* CullPasses = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.CullPasses"));
	IConsoleVariable* ParallelSetup = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.ParallelSetup"));
	IConsoleVariable* ParallelCompile = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.ParallelCompile"));
	if (!ParallelSetup || !ParallelCompile)
	{
		AddInfo(TEXT("Skipping reserved buffer culling regression: parallel RDG tasks are not available in this build."));
		return true;
	}
	// Console overrides outrank temporary values; reject them before changing any test state.
	for (IConsoleVariable* Variable : { CullPasses, ParallelSetup, ParallelCompile })
	{
		if ((Variable->GetFlags() & ECVF_SetByMask) > ECVF_SetByTemp)
		{
			AddInfo(FString::Printf(TEXT("Skipping reserved buffer culling regression: %s has a higher-priority override than ECVF_SetByTemp."),
				*IConsoleManager::Get().FindConsoleObjectName(Variable)));
			return true;
		}
	}
	const FName OverrideTag("ReservedBufferCommitTest");
	CullPasses->Set(1, ECVF_SetByTemp, OverrideTag);
	ParallelSetup->Set(1, ECVF_SetByTemp, OverrideTag);
	ParallelCompile->Set(1, ECVF_SetByTemp, OverrideTag);

	FReservedBufferCommitTestCase Cases[] = {
		{ TEXT("CommitSurvivesCulledFirstRead"), false, false },
		{ TEXT("CommitSurvivesFullyCulledGraph"), true, false },
		{ TEXT("NewerCommitBeforeLiveUseWins"), false, true },
		{ TEXT("NewerPendingCommitWins"), true, true },
		{ TEXT("CommitSurvivesCulledLastRead"), true, false, true },
		{ TEXT("NewerPendingCommitAfterLastReadWins"), true, true, true },
		{ TEXT("CommitSurvivesExternalAccessBoundary"), true, false, false, true },
		{ .Name = TEXT("CommitBeforeLaterFixedCommitOfSameSize"), .bReadInNextGraph = false, .bQueueNewerCommit = false, .bFixedCommitAfterRead = true },
		{ .Name = TEXT("CommitAfterFixedCommitOfSameSize"), .bReadInNextGraph = false, .bQueueNewerCommit = false, .bFixedCommitBeforeCommit = true },
		{ .Name = TEXT("SameSizeCommittedTwice"), .bReadInNextGraph = false, .bQueueNewerCommit = false, .bCommitTwice = true },
	};
	// Cross the resource-count threshold in Execute without allocating unrelated GPU backing.
	for (const bool bDeferredSize : { false, true })
	{
		for (int32 ExtraBufferCount : { 0, 64 })
		{
			for (FReservedBufferCommitTestCase& TestCase : Cases)
			{
				TestCase.Value = 0;
				TestCase.bCulledPassExecuted = false;
				ENQUEUE_RENDER_COMMAND(TestReservedBufferCommit)([&TestCase, ExtraBufferCount, bDeferredSize](FRHICommandListImmediate& RHICmdList)
				{
					ExecuteReservedBufferCommitCase(RHICmdList, TestCase, ExtraBufferCount, bDeferredSize);
				});
				FlushRenderingCommands();

				const FString CaseName = FString::Printf(TEXT("%s.%s.%s"),
					bDeferredSize ? TEXT("Deferred") : TEXT("Fixed"),
					ExtraBufferCount == 0 ? TEXT("Serial") : TEXT("Parallel"),
					TestCase.Name);
				TestFalse(CaseName + TEXT(".UnusedReadIsCulled"), TestCase.bCulledPassExecuted);
				TestEqual(CaseName, TestCase.Value, ExpectedValue);
			}
		}
	}
	ParallelCompile->Unset(ECVF_SetByTemp, OverrideTag);
	ParallelSetup->Unset(ECVF_SetByTemp, OverrideTag);
	CullPasses->Unset(ECVF_SetByTemp, OverrideTag);
	return true;
}

#endif
