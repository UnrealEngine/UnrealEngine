// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphPrivate.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RHIValidationCommon.h"
#include "Templates/UniquePtr.h"
#include "UnifiedBuffer.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RDG::EarlyAsyncComputeTests
{
	BEGIN_SHADER_PARAMETER_STRUCT(FClearParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, Output)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FCopyParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, Input)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, Output)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FCopyBufferParameters, )
		RDG_BUFFER_ACCESS(Source, ERHIAccess::CopySrc)
		RDG_BUFFER_ACCESS(Destination, ERHIAccess::CopyDest)
	END_SHADER_PARAMETER_STRUCT()

	constexpr uint32 BufferSize = 64 * 1024;

	int32 GTestRunIndex = 0;

	class FWaitReportCapture final : public FOutputDevice
	{
	public:
		FWaitReportCapture()
			: LogVerbosityBefore(LogRDG.GetVerbosity())
		{
			LogRDG.SetVerbosity(ELogVerbosity::Verbose);
			GLog->AddOutputDevice(this);
		}

		virtual ~FWaitReportCapture()
		{
			GLog->RemoveOutputDevice(this);
			LogRDG.SetVerbosity(LogVerbosityBefore);
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Verbosity != ELogVerbosity::Warning || Category != LogRDG.GetCategoryName())
			{
				return;
			}

			const FStringView Line(Message);

			if (Line.Contains(TEXT(": early async compute pass '")) && Line.Contains(TEXT("' waits: ")))
			{
				Reports.Emplace(Message);
			}
		}

		const ELogVerbosity::Type LogVerbosityBefore;
		TArray<FString> Reports;
	};

	enum class ETaggedPassNearUntagged : uint8
	{
		None,
		IndependentBefore,
		ReadsAfter
	};

	struct FTestGraph
	{
		uint32 Value = 0;
		bool bWriteBeforeEarlyPass = false;
		bool bCheckDependentJoin = false;
		int32 ExpectedHoistedPasses = 0;
		ERHIAccess FinalAccess = ERHIAccess::SRVMask;
		ERHIAccess ExpectedAccessAfterGraph = ERHIAccess::Unknown;
		bool bGraphicsSetupTask = false;
		bool bComputeSetupTask = false;
		bool bCopyFromUpload = false;
		bool bCopyFromConvertedBuffer = false;
		bool bCopyFromConvertedUpload = false;
		bool bCopyBufferRegion = false;
		bool bCopyFromAllocated = false;
		bool bCopyFromNewPoolBuffer = false;
		bool bRegisterOnly = false;
		bool bAllocateOnly = false;
		bool bExternalAccessAfterAllocation = false;
		bool bWriteAfterAllocation = false;
		bool bAllocateOutsideGraph = false;
		bool bExternalAccessOnAllocated = false;
		bool bUnpooledBufferInOrderUse = false;
		bool bUploadOnly = false;
		bool bCopyFromGraphCreated = false;
		bool bExpectGraphCreatedRecycled = false;
		bool bInOrderGraphCreatedOnly = false;
		bool bPropagatedDemotion = false;
		bool bFreshBuffer = false;
		bool bFeatureOffBefore = false;
		bool bInOrderReadBefore = false;
		bool bInOrderWrite = false;
		bool bNoForkPoint = false;
		bool bGraphOrder = false;
		bool bExternalAccessBeforeEarlyPass = false;
		bool bExternalAccessAfterEarlyWrite = false;
		bool bExternalAccessAfterEarlyPasses = false;
		bool bVertexStreamAccessAfterEarlyPasses = false;
		bool bCopySourceAccessAfterEarlyPasses = false;
		bool bAsyncReadAfterExternalAccess = false;
		bool bAsyncReadOfExternalAccess = false;
		bool bNoEarlyWrite = false;
		bool bExternalAccessAfterHandoff = false;
		ERHIPipeline ExternalAccessAfterHandoffPipelines = ERHIPipeline::All;
		bool bUnusedReadBeforeEarlyPass = false;
		bool bConvertBeforeEarlyPass = false;
		bool bSetupTaskUpload = false;
		bool bGraphicsReadsSetupUpload = false;
		bool bScatterUpload = false;
		bool bGraphicsReadAfterEarlyRead = false;
		bool bCopyFromReservedBuffer = false;
		bool bCopyFromExternalAccess = false;
		bool bSerialSetup = false;
		bool bTerminalExternalAccess = false;
		bool bTerminalNotHandedOff = false;
		bool bUntaggedAsyncReadsGraphics = false;
		bool bIndependentAsyncAfterTerminal = false;
		bool bHistoryAsyncAfterTerminal = false;
		ETaggedPassNearUntagged TaggedPassNearUntagged = ETaggedPassNearUntagged::None;
		bool bExpectNoReportedWait = false;
		uint32 SetupUploadSize = BufferSize;
		uint32 AllocatedSize = BufferSize;
		int32 ExpectedQueueOrderPasses = 0;
		ERDGEarlyAsyncComputeStatus ExpectedDemotion = ERDGEarlyAsyncComputeStatus::None;

		bool ReadsBack() const
		{
			return !bRegisterOnly && !bAllocateOnly && !bUnpooledBufferInOrderUse && !bUploadOnly && !bInOrderGraphCreatedOnly && !bTerminalExternalAccess && !bUntaggedAsyncReadsGraphics;
		}
	};

	struct FTestGraphResult
	{
		TUniquePtr<FRHIGPUBufferReadback> Readback;
		TUniquePtr<FRHIGPUBufferReadback> AsyncReadback;
		const FRHIViewableResource* GraphCreatedRHI = nullptr;
		int32 StatusDeltas[(int32)ERDGEarlyAsyncComputeStatus::Num] = {};

		uint32 ReadbackValue = 0;
		uint32 AsyncReadbackValue = 0;
		int32 FirstWaitReportIndex = 0;
		int32 NumWaitReports = 0;
		uint32 JoinPassIndex = MAX_uint32;
		uint32 IndependentPassIndex = MAX_uint32;
		uint32 GraphicsReadPassIndex = MAX_uint32;
		ERHIAccess AccessAfterGraph = ERHIAccess::Unknown;
		ERHIAccess HandedOffAccessAfterGraph = ERHIAccess::Unknown;
		ERHIPipeline HandedOffPipelinesAfterGraph = ERHIPipeline::None;
		ERHIPipeline PipelinesAfterGraph = ERHIPipeline::None;
	};

	bool IsReservedCommitOnAsyncComputeSupported()
	{
		return GRHIGlobals.ReservedResources.Supported && GRHIGlobals.ReservedResources.SupportsCommitOnAsyncCompute;
	}

	FRDGPassRef AddClearPass(
		FRDGBuilder& GraphBuilder,
		FRDGBufferRef Buffer,
		uint32 Value,
		const TCHAR* Name,
		ERDGPassFlags Flags = ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers)
	{
		FClearParameters* PassParameters = GraphBuilder.AllocParameters<FClearParameters>();
		PassParameters->Output = GraphBuilder.CreateUAV(Buffer);

		return GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, Flags,
			[PassParameters, Value](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
			{
				RHICmdList.ClearUAVUint(PassParameters->Output->GetRHI(), FUintVector4(Value));
			});
	}

	// Reads the input and clears the output on a compute command list.
	FRDGPassRef AddReadClearPass(
		FRDGBuilder& GraphBuilder,
		FRDGBufferRef Input,
		FRDGBufferRef Output,
		uint32 Value,
		const TCHAR* Name,
		ERDGPassFlags Flags)
	{
		FCopyParameters* PassParameters = GraphBuilder.AllocParameters<FCopyParameters>();
		PassParameters->Input = GraphBuilder.CreateSRV(Input);
		PassParameters->Output = GraphBuilder.CreateUAV(Output);

		return GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, Flags,
			[PassParameters, Value](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
			{
				RHICmdList.ClearUAVUint(PassParameters->Output->GetRHI(), FUintVector4(Value));
			});
	}

	// Stays on the graphics pipe: its lambda takes a graphics command list.
	FRDGPassRef AddGraphicsClearPass(
		FRDGBuilder& GraphBuilder,
		FRDGBufferRef Buffer,
		uint32 Value,
		const TCHAR* Name)
	{
		FClearParameters* PassParameters = GraphBuilder.AllocParameters<FClearParameters>();
		PassParameters->Output = GraphBuilder.CreateUAV(Buffer);

		return GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, ERDGPassFlags::Compute,
			[PassParameters, Value](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				RHICmdList.ClearUAVUint(PassParameters->Output->GetRHI(), FUintVector4(Value));
			});
	}

	// Moves to async compute with the passes producing the buffer.
	FRDGPassRef AddReadbackPass(FRDGBuilder& GraphBuilder, FRHIGPUBufferReadback* Readback, FRDGBufferRef Buffer)
	{
		FReadbackBufferParameters* PassParameters = GraphBuilder.AllocParameters<FReadbackBufferParameters>();
		PassParameters->Buffer = Buffer;

		return GraphBuilder.AddPass(RDG_EVENT_NAME("Readback"), PassParameters, ERDGPassFlags::Readback | ERDGPassFlags::AsyncComputeWithProducers,
			[Readback, Buffer](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
			{
				Readback->EnqueueCopy(RHICmdList, Buffer->GetRHI(), BufferSize);
			});
	}

	// Stays on the graphics pipe: its lambda takes a graphics command list.
	FRDGPassRef AddGraphicsCopyPass(FRDGBuilder& GraphBuilder, FRDGBufferRef Destination, FRDGBufferRef Source)
	{
		FCopyBufferParameters* PassParameters = GraphBuilder.AllocParameters<FCopyBufferParameters>();
		PassParameters->Source = Source;
		PassParameters->Destination = Destination;

		return GraphBuilder.AddPass(RDG_EVENT_NAME("GraphicsCopy"), PassParameters, ERDGPassFlags::Copy,
			[Source, Destination](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				RHICmdList.CopyBufferRegion(Destination->GetRHI(), 0, Source->GetRHI(), 0, BufferSize);
			});
	}

	// Fills the buffer on the CPU from a setup task, like a scatter upload. The second lock replaces the first one's contents.
	void AddSetupTaskUpload(FRDGBuilder& GraphBuilder, FRHIBuffer* BufferRHI, uint32 Value)
	{
		const bool bCondition = true;

		GraphBuilder.AddCommandListSetupTask([BufferRHI, Value](FRHIComputeCommandList& RHICmdList)
		{
			const uint32 LockValues[] = { ~Value, Value };

			for (uint32 LockValue : LockValues)
			{
				uint32* Data = static_cast<uint32*>(RHICmdList.LockBuffer(BufferRHI, 0, BufferSize, RLM_WriteOnly));

				for (uint32& DataValue : MakeArrayView(Data, BufferSize / sizeof(uint32)))
				{
					DataValue = LockValue;
				}

				RHICmdList.UnlockBuffer(BufferRHI);
			}
		}, bCondition);
	}

	void AddGraphCreatedClearPass(FRDGBuilder& GraphBuilder, FRDGBufferRef Buffer, uint32 Value, FTestGraphResult& Result)
	{
		FClearParameters* PassParameters = GraphBuilder.AllocParameters<FClearParameters>();
		PassParameters->Output = GraphBuilder.CreateUAV(Buffer);

		GraphBuilder.AddPass(RDG_EVENT_NAME("ClearGraphCreated"), PassParameters, ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers,
			[PassParameters, Value, &Result](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
			{
				FRHIUnorderedAccessView* OutputUAV = PassParameters->Output->GetRHI();
				Result.GraphCreatedRHI = OutputUAV->GetResource();
				RHICmdList.ClearUAVUint(OutputUAV, FUintVector4(Value));
			});
	}

	// Writes Buffer, or transient buffers if it's null, on the graphics pipe in a graph without early passes.
	void ExecuteInOrderGraph(FRHICommandListImmediate& RHICmdList, const TRefCountPtr<FRDGPooledBuffer>& PooledBuffer)
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("EarlyAsyncComputeTest_InOrder"));

		for (int32 Index = 0; Index < 4; ++Index)
		{
			FRDGBufferRef Buffer = PooledBuffer
				? GraphBuilder.RegisterExternalBuffer(PooledBuffer)
				: GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.InOrder"));

			FClearParameters* PassParameters = GraphBuilder.AllocParameters<FClearParameters>();
			PassParameters->Output = GraphBuilder.CreateUAV(Buffer);

			GraphBuilder.AddPass(RDG_EVENT_NAME("InOrderClear"), PassParameters, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
				[PassParameters](FRDGAsyncTask, FRHIComputeCommandList& RHICmdListPass)
				{
					RHICmdListPass.ClearUAVUint(PassParameters->Output->GetRHI(), FUintVector4(0xdeadbeef));
				});
		}

		GraphBuilder.Execute();
	}

	// Copies the buffer on the graphics pipe in a graph with default builder flags, like a readback between frames.
	void ExecuteInOrderReadGraph(FRHICommandListImmediate& RHICmdList, const TRefCountPtr<FRDGPooledBuffer>& PooledBuffer)
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("EarlyAsyncComputeTest_InOrderRead"));
		FRDGBufferRef Buffer = GraphBuilder.RegisterExternalBuffer(PooledBuffer);

		FRDGBufferDesc DestinationDesc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
		DestinationDesc.Usage |= EBufferUsageFlags::SourceCopy;
		FRDGBufferRef Destination = GraphBuilder.CreateBuffer(DestinationDesc, TEXT("EarlyAsyncComputeTest.InOrderRead"));
		GraphBuilder.ConvertToExternalBuffer(Destination);

		AddGraphicsCopyPass(GraphBuilder, Destination, Buffer);
		GraphBuilder.Execute();
	}

	// Allocates a buffer that an early async compute graph hands off without using it early.
	TRefCountPtr<FRDGPooledBuffer> ExecuteHandOffGraph(FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("EarlyAsyncComputeTest_HandOff"), ERDGBuilderFlags::ParallelCompile | ERDGBuilderFlags::EarlyAsyncCompute);
		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.HandedOff"));

		AddGraphicsClearPass(GraphBuilder, Buffer, 0, TEXT("GraphicsClearHandedOff"));
		TRefCountPtr<FRDGPooledBuffer> PooledBuffer = GraphBuilder.ConvertToExternalBuffer(Buffer);
		GraphBuilder.SetEarlyAsyncComputeForkPoint();
		GraphBuilder.Execute();
		return PooledBuffer;
	}

	void ExecuteAndCountStatuses(FRDGBuilder& GraphBuilder, int32 (&OutStatusDeltas)[(int32)ERDGEarlyAsyncComputeStatus::Num])
	{
		int32 CountsBefore[(int32)ERDGEarlyAsyncComputeStatus::Num];
		FMemory::Memcpy(CountsBefore, GRDGEarlyAsyncComputeStatusCounts, sizeof(CountsBefore));

		GraphBuilder.Execute();

		for (int32 StatusIndex = 0; StatusIndex < (int32)ERDGEarlyAsyncComputeStatus::Num; ++StatusIndex)
		{
			OutStatusDeltas[StatusIndex] = GRDGEarlyAsyncComputeStatusCounts[StatusIndex] - CountsBefore[StatusIndex];
		}
	}

	void ExecuteTestGraph(
		FRHICommandListImmediate& RHICmdList,
		const TRefCountPtr<FRDGPooledBuffer>& PooledBuffer,
		const TRefCountPtr<FRDGPooledBuffer>& FreshBuffer,
		TRefCountPtr<FRDGPooledBuffer>& AllocatedBuffer,
		const TRefCountPtr<FRDGPooledBuffer>& TerminalBuffer,
		const TRefCountPtr<FRDGPooledBuffer>& HistoryBuffer,
		TRefCountPtr<FRDGPooledBuffer>& SetupUploadBuffer,
		FRDGScatterUploadBuffer& ScatterUploader,
		const FTestGraph& TestGraph,
		FTestGraphResult& Result)
	{
		if (TestGraph.bInOrderGraphCreatedOnly)
		{
			const TRefCountPtr<FRDGPooledBuffer> NoPooledBuffer;
			ExecuteInOrderGraph(RHICmdList, NoPooledBuffer);
			return;
		}

		// Pool states aren't tracked while the feature is off, so the next graph can't rely on earlier handoffs.
		if (TestGraph.bFeatureOffBefore)
		{
			TGuardValue<int32> FeatureGuard(GRDGEarlyAsyncCompute, 0);
			ExecuteInOrderGraph(RHICmdList, PooledBuffer);
		}

		if (TestGraph.bInOrderReadBefore)
		{
			ExecuteInOrderReadGraph(RHICmdList, PooledBuffer);
		}

		TRefCountPtr<FRDGPooledBuffer> HandedOffBuffer;

		if (TestGraph.bExternalAccessAfterHandoff)
		{
			HandedOffBuffer = ExecuteHandOffGraph(RHICmdList);
		}

		if (TestGraph.bAllocateOutsideGraph)
		{
			AllocatedBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(TestGraph.AllocatedSize), TEXT("EarlyAsyncComputeTest.AllocatedOutsideGraph"));
		}

		// Setup tasks only run as tasks with parallel execution.
		ERDGBuilderFlags BuilderFlags = ERDGBuilderFlags::ParallelCompile;

		if (!TestGraph.bSerialSetup)
		{
			BuilderFlags |= ERDGBuilderFlags::ParallelSetup;
		}

		if (!TestGraph.bGraphOrder)
		{
			BuilderFlags |= ERDGBuilderFlags::EarlyAsyncCompute;
		}

		if (TestGraph.bSetupTaskUpload)
		{
			BuilderFlags |= ERDGBuilderFlags::ParallelExecute;
		}

		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("EarlyAsyncComputeTest_%d_%08x", GTestRunIndex, TestGraph.Value), BuilderFlags);
		FRDGBufferRef Buffer = GraphBuilder.RegisterExternalBuffer(TestGraph.bFreshBuffer ? FreshBuffer : PooledBuffer);

		// Like a frame with nothing to evaluate: the shared buffer is registered but no pass uses it.
		if (!TestGraph.ReadsBack())
		{
			if (TestGraph.bAllocateOnly)
			{
				FRDGBufferRef NewBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(TestGraph.AllocatedSize), TEXT("EarlyAsyncComputeTest.Allocated"));
				AllocatedBuffer = GraphBuilder.ConvertToExternalBuffer(NewBuffer);

				if (TestGraph.bWriteAfterAllocation)
				{
					AddGraphicsClearPass(GraphBuilder, NewBuffer, 0, TEXT("GraphicsClearAllocated"));
				}

				if (TestGraph.bExternalAccessAfterAllocation)
				{
					GraphBuilder.UseExternalAccessMode(NewBuffer, ERHIAccess::SRVCompute, ERHIPipeline::All);
				}
			}

			if (TestGraph.bUnpooledBufferInOrderUse)
			{
				const TCHAR* Name = TEXT("EarlyAsyncComputeTest.UnpooledBuffer");
				const FRDGBufferDesc Desc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
				const FRHIBufferCreateDesc CreateDesc = FRHIBufferCreateDesc::Create(Name, Desc.GetSize(), Desc.BytesPerElement, Desc.Usage).SetInitialState(ERHIAccess::UAVCompute);
				AllocatedBuffer = new FRDGPooledBuffer(RHICmdList, RHICmdList.CreateBuffer(CreateDesc), Desc, Desc.NumElements, Name);

				FRDGBufferRef NewBuffer = GraphBuilder.RegisterExternalBuffer(AllocatedBuffer);
				AddGraphicsClearPass(GraphBuilder, NewBuffer, 0, TEXT("GraphicsClearUnpooledBuffer"));
				GraphBuilder.UseExternalAccessMode(NewBuffer, ERHIAccess::SRVCompute, ERHIPipeline::All);
			}

			if (TestGraph.bTerminalExternalAccess)
			{
				FRDGBufferRef Terminal = TestGraph.bTerminalNotHandedOff ? Buffer : GraphBuilder.RegisterExternalBuffer(TerminalBuffer);

				if (!TestGraph.bTerminalNotHandedOff)
				{
					AddGraphicsClearPass(GraphBuilder, Terminal, 0, TEXT("GraphicsClearTerminal"));
				}

				GraphBuilder.UseExternalAccessMode(Terminal, ERHIAccess::SRVCompute, ERHIPipeline::All);

				// The graphics pass flushes the terminal transition.
				AddGraphicsClearPass(GraphBuilder, GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.TerminalFlush")), 0, TEXT("GraphicsClearTerminalFlush"));

				if (TestGraph.bIndependentAsyncAfterTerminal)
				{
					FRDGBufferRef IndependentBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Independent"));
					AddClearPass(GraphBuilder, IndependentBuffer, 0, TEXT("IndependentAsyncClear"), ERDGPassFlags::AsyncCompute | ERDGPassFlags::NeverCull);
				}

				if (TestGraph.bHistoryAsyncAfterTerminal)
				{
					FRDGBufferRef HistoryOutput = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.HistoryOutput"));
					AddReadClearPass(GraphBuilder, GraphBuilder.RegisterExternalBuffer(HistoryBuffer), HistoryOutput, 0, TEXT("HistoryAsyncReadClear"), ERDGPassFlags::AsyncCompute | ERDGPassFlags::NeverCull);
				}
			}

			if (TestGraph.bUntaggedAsyncReadsGraphics)
			{
				FRDGBufferRef GraphicsInput = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.UntaggedInput"));
				AddGraphicsClearPass(GraphBuilder, GraphicsInput, 0, TEXT("GraphicsClearUntaggedInput"));

				if (TestGraph.TaggedPassNearUntagged == ETaggedPassNearUntagged::IndependentBefore)
				{
					FRDGBufferRef TaggedOutput = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.TaggedOutput"));
					AddClearPass(GraphBuilder, TaggedOutput, 0, TEXT("TaggedAsyncClear"), ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers | ERDGPassFlags::NeverCull);
				}

				FRDGBufferRef UntaggedBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Untagged"));
				AddReadClearPass(GraphBuilder, GraphicsInput, UntaggedBuffer, 0, TEXT("UntaggedAsyncReadClear"), ERDGPassFlags::AsyncCompute | ERDGPassFlags::NeverCull);

				if (TestGraph.TaggedPassNearUntagged == ETaggedPassNearUntagged::ReadsAfter)
				{
					FRDGBufferRef TaggedOutput = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.TaggedOutput"));
					AddReadClearPass(GraphBuilder, UntaggedBuffer, TaggedOutput, 0, TEXT("TaggedAsyncReadClear"), ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers | ERDGPassFlags::NeverCull);
				}
			}

			if (TestGraph.bUploadOnly)
			{
				constexpr uint32 NumValues = BufferSize / sizeof(uint32);

				uint32* UploadData = GraphBuilder.AllocPODArray<uint32>(NumValues);
				FMemory::Memzero(UploadData, BufferSize);
				GraphBuilder.QueueBufferUpload(Buffer, UploadData, BufferSize, ERDGInitialDataFlags::NoCopy);
			}

			if (!TestGraph.bNoForkPoint)
			{
				GraphBuilder.SetEarlyAsyncComputeForkPoint();
			}

			ExecuteAndCountStatuses(GraphBuilder, Result.StatusDeltas);

			if (TestGraph.bTerminalExternalAccess)
			{
				FRHIBuffer* TerminalRHI = TestGraph.bTerminalNotHandedOff ? PooledBuffer->GetRHI() : TerminalBuffer->GetRHI();
				RHICmdList.EnqueueLambda([&Result, TerminalRHI](FRHICommandListImmediate& RHICmdListLambda)
				{
					Result.AccessAfterGraph = TerminalRHI->GetTrackedAccess_Unsafe();
					Result.PipelinesAfterGraph = RHICmdListLambda.GetContext().GetTrackedPipelines(TerminalRHI);
				});
			}

			if (TestGraph.bAllocateOnly)
			{
				FRHIBuffer* AllocatedBufferRHI = AllocatedBuffer->GetRHI();
				RHICmdList.EnqueueLambda([&Result, AllocatedBufferRHI](FRHICommandListImmediate&)
				{
					Result.AccessAfterGraph = AllocatedBufferRHI->GetTrackedAccess_Unsafe();
				});
			}

			return;
		}

		if (TestGraph.bWriteBeforeEarlyPass)
		{
			AddGraphicsClearPass(GraphBuilder, Buffer, 0, TEXT("GraphicsClear"));
		}

		if (TestGraph.bInOrderWrite)
		{
			AddGraphicsClearPass(GraphBuilder, Buffer, TestGraph.Value, TEXT("InOrderClear"));
		}

		// Nothing reads the pass's output, so culling removes it.
		if (TestGraph.bUnusedReadBeforeEarlyPass)
		{
			FRDGBufferRef UnusedBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Unused"));

			FCopyParameters* PassParameters = GraphBuilder.AllocParameters<FCopyParameters>();
			PassParameters->Input = GraphBuilder.CreateSRV(Buffer);
			PassParameters->Output = GraphBuilder.CreateUAV(UnusedBuffer);

			GraphBuilder.AddPass(RDG_EVENT_NAME("GraphicsUnusedRead"), PassParameters, ERDGPassFlags::Compute,
				[](FRDGAsyncTask, FRHICommandList&)
				{
				});
		}

		FRDGBufferRef GraphicsExternalAccessBuffer = nullptr;

		if (TestGraph.bExternalAccessBeforeEarlyPass)
		{
			GraphicsExternalAccessBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.ExternalAccess"));
			GraphBuilder.ConvertToExternalBuffer(GraphicsExternalAccessBuffer);
			AddGraphicsClearPass(GraphBuilder, GraphicsExternalAccessBuffer, ~TestGraph.Value, TEXT("GraphicsClearExternalAccess"));
			GraphBuilder.UseExternalAccessMode(GraphicsExternalAccessBuffer, ERHIAccess::SRVCompute, ERHIPipeline::All);
		}

		// Raw readers on both pipes read the buffer after an early write.
		if (TestGraph.bExternalAccessAfterEarlyWrite)
		{
			FRDGBufferRef AccessModeBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.EarlyExternalAccess"));
			GraphBuilder.ConvertToExternalBuffer(AccessModeBuffer);
			AddClearPass(GraphBuilder, AccessModeBuffer, 0, TEXT("EarlyClearExternalAccess"));
			GraphBuilder.UseExternalAccessMode(AccessModeBuffer, ERHIAccess::SRVCompute, ERHIPipeline::All);
		}

		FRDGBufferRef BufferConvertedBefore = nullptr;

		if (TestGraph.bConvertBeforeEarlyPass)
		{
			BufferConvertedBefore = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.ConvertedBefore"));
			GraphBuilder.ConvertToExternalBuffer(BufferConvertedBefore);
		}

		FRDGBufferRef GraphCreatedBuffer = nullptr;

		if (TestGraph.bCopyFromGraphCreated)
		{
			GraphCreatedBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.GraphCreated"));
		}

		constexpr uint32 NumValues = BufferSize / sizeof(uint32);
		const bool bCondition = true;

		if (TestGraph.bGraphicsSetupTask)
		{
			GraphBuilder.AddCommandListSetupTask([](FRHICommandList&)
			{
			}, bCondition);
		}

		if (TestGraph.bComputeSetupTask)
		{
			GraphBuilder.AddCommandListSetupTask([](FRHIComputeCommandList&)
			{
			}, bCondition);
		}

		// After an in-order write or an unused read, only the readback accesses the buffer early.
		const bool bClearEarly = !TestGraph.bInOrderWrite && !TestGraph.bUnusedReadBeforeEarlyPass && !TestGraph.bGraphicsReadAfterEarlyRead && !TestGraph.bNoEarlyWrite;

		if (TestGraph.bCopyFromUpload || TestGraph.bCopyFromConvertedUpload)
		{
			uint32* UploadData = GraphBuilder.AllocPODArray<uint32>(NumValues);

			for (uint32& UploadValue : MakeArrayView(UploadData, NumValues))
			{
				UploadValue = TestGraph.Value;
			}

			FRDGBufferRef UploadBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressUploadDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Upload"));

			// Like a persistent upload buffer growing: converted to external before its upload.
			if (TestGraph.bCopyFromConvertedUpload)
			{
				GraphBuilder.ConvertToExternalBuffer(UploadBuffer);
			}

			GraphBuilder.QueueBufferUpload(UploadBuffer, UploadData, BufferSize, ERDGInitialDataFlags::NoCopy);

			MemcpyResource(GraphBuilder, Buffer, UploadBuffer, { NumValues, 0, 0 });
		}
		else if (TestGraph.bSetupTaskUpload)
		{
			// Persistent and grown like a scatter upload buffer: later graphs reuse the buffer the previous one handed off.
			FRDGBufferRef UploadBuffer = nullptr;

			if (!SetupUploadBuffer || SetupUploadBuffer->Desc.GetSize() < TestGraph.SetupUploadSize)
			{
				UploadBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(TestGraph.SetupUploadSize), TEXT("EarlyAsyncComputeTest.SetupUpload"));
				SetupUploadBuffer = GraphBuilder.ConvertToExternalBuffer(UploadBuffer);
			}
			else
			{
				UploadBuffer = GraphBuilder.RegisterExternalBuffer(SetupUploadBuffer);
			}

			AddSetupTaskUpload(GraphBuilder, SetupUploadBuffer->GetRHI(), TestGraph.Value);

			if (TestGraph.bGraphicsReadsSetupUpload)
			{
				AddGraphicsCopyPass(GraphBuilder, Buffer, UploadBuffer);
			}
			else
			{
				MemcpyResource(GraphBuilder, Buffer, UploadBuffer, { NumValues, 0, 0 });
			}
		}
		else if (TestGraph.bScatterUpload)
		{
			const bool bFloat4Buffer = false;
			ScatterUploader.Init(GraphBuilder, NumValues, sizeof(uint32), bFloat4Buffer, TEXT("EarlyAsyncComputeTest.Scatter"));

			for (uint32 ValueIndex = 0; ValueIndex < NumValues; ++ValueIndex)
			{
				ScatterUploader.Add(ValueIndex, &TestGraph.Value);
			}

			ScatterUploader.ResourceUploadTo(GraphBuilder, Buffer);
		}
		else if (TestGraph.bCopyBufferRegion)
		{
			FRDGBufferRef SourceBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.CopySource"));
			GraphBuilder.ConvertToExternalBuffer(SourceBuffer);

			AddClearPass(GraphBuilder, SourceBuffer, TestGraph.Value, TEXT("EarlyClearCopySource"));
			AddCopyBufferPass(GraphBuilder, Buffer, SourceBuffer);
		}
		else if (TestGraph.bCopyFromConvertedBuffer)
		{
			// Like a persistent buffer growing: created and converted to external, then written and read early.
			FRDGBufferRef ConvertedBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Converted"));
			GraphBuilder.ConvertToExternalBuffer(ConvertedBuffer);

			AddClearPass(GraphBuilder, ConvertedBuffer, TestGraph.Value, TEXT("EarlyClearConverted"));
			MemcpyResource(GraphBuilder, Buffer, ConvertedBuffer, { NumValues, 0, 0 });
		}
		else if (BufferConvertedBefore)
		{
			AddClearPass(GraphBuilder, BufferConvertedBefore, TestGraph.Value, TEXT("EarlyClearConvertedBefore"));
			MemcpyResource(GraphBuilder, Buffer, BufferConvertedBefore, { NumValues, 0, 0 });
		}
		else if (TestGraph.bCopyFromNewPoolBuffer)
		{
			// Allocated outside of a graph: the buffer was never handed off.
			const FRDGBufferDesc NewDesc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize + 16);
			const TRefCountPtr<FRDGPooledBuffer> NewPooledBuffer = AllocatePooledBuffer(NewDesc, TEXT("EarlyAsyncComputeTest.NewPoolBuffer"), ERDGPooledBufferAlignment::None);

			FRDGBufferRef NewBuffer = GraphBuilder.RegisterExternalBuffer(NewPooledBuffer);
			AddClearPass(GraphBuilder, NewBuffer, TestGraph.Value, TEXT("EarlyClearNewPoolBuffer"));
			MemcpyResource(GraphBuilder, Buffer, NewBuffer, { NumValues, 0, 0 });
		}
		else if (TestGraph.bCopyFromAllocated)
		{
			FRDGBufferRef RegisteredBuffer = GraphBuilder.RegisterExternalBuffer(AllocatedBuffer);
			AddClearPass(GraphBuilder, RegisteredBuffer, TestGraph.Value, TEXT("EarlyClearAllocated"));
			MemcpyResource(GraphBuilder, Buffer, RegisteredBuffer, { NumValues, 0, 0 });
		}
		else if (GraphCreatedBuffer)
		{
			AddGraphCreatedClearPass(GraphBuilder, GraphCreatedBuffer, TestGraph.Value, Result);
			MemcpyResource(GraphBuilder, Buffer, GraphCreatedBuffer, { NumValues, 0, 0 });
		}
		else if (TestGraph.bPropagatedDemotion)
		{
			// The first async compute pass waits for a graphics clear, so no later one starts early.
			FRDGBufferRef PropagationBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Propagation"));
			GraphBuilder.ConvertToExternalBuffer(PropagationBuffer);
			AddGraphicsClearPass(GraphBuilder, PropagationBuffer, 0, TEXT("GraphicsClearPropagation"));
			AddClearPass(GraphBuilder, PropagationBuffer, 1, TEXT("WaitingClear"));
			AddClearPass(GraphBuilder, Buffer, TestGraph.Value, TEXT("EarlyClear"));
		}
		else if (TestGraph.bCopyFromReservedBuffer && IsReservedCommitOnAsyncComputeSupported())
		{
			FRDGBufferDesc ReservedDesc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
			ReservedDesc.Usage |= EBufferUsageFlags::ReservedResource;

			FRDGBufferRef ReservedBuffer = GraphBuilder.CreateBuffer(ReservedDesc, TEXT("EarlyAsyncComputeTest.Reserved"));
			GraphBuilder.ConvertToExternalBuffer(ReservedBuffer);
			GraphBuilder.QueueCommitReservedBuffer(ReservedBuffer, BufferSize);
			AddClearPass(GraphBuilder, ReservedBuffer, TestGraph.Value, TEXT("EarlyClearReserved"));
			MemcpyResource(GraphBuilder, Buffer, ReservedBuffer, { NumValues, 0, 0 });
		}
		else if (TestGraph.bCopyFromExternalAccess)
		{
			// Handed off by an earlier graph, so only the external access mode holds the copy back.
			FRDGBufferRef SourceBuffer = GraphBuilder.RegisterExternalBuffer(FreshBuffer);
			GraphBuilder.UseExternalAccessMode(SourceBuffer, ERHIAccess::SRVCompute, ERHIPipeline::All);
			MemcpyResource(GraphBuilder, Buffer, SourceBuffer, { NumValues, 0, 0 });
		}
		else if (bClearEarly)
		{
			AddClearPass(GraphBuilder, Buffer, TestGraph.Value, TEXT("EarlyClear"));
		}

		FRDGPassRef ReadbackPass = AddReadbackPass(GraphBuilder, Result.Readback.Get(), Buffer);
		FRDGPassRef IndependentPass = nullptr;
		FRDGPassRef GraphicsReadPass = nullptr;

		// A graphics read after an early read adds no dependency of its own.
		if (TestGraph.bGraphicsReadAfterEarlyRead)
		{
			FRDGBufferRef Destination = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.GraphicsRead"));
			GraphBuilder.ConvertToExternalBuffer(Destination);
			GraphicsReadPass = AddGraphicsCopyPass(GraphBuilder, Destination, Buffer);
		}

		if (TestGraph.bCheckDependentJoin)
		{
			IndependentPass = GraphBuilder.AddPass(RDG_EVENT_NAME("IndependentGraphics"), ERDGPassFlags::NeverCull,
				[](FRDGAsyncTask, FRHICommandList&)
				{
				});
		}

		GraphBuilder.SetBufferAccessFinal(Buffer, TestGraph.FinalAccess);

		if (TestGraph.bExternalAccessAfterEarlyPasses)
		{
			GraphBuilder.UseExternalAccessMode(Buffer, ERHIAccess::SRVCompute, ERHIPipeline::All);
		}

		if (TestGraph.bVertexStreamAccessAfterEarlyPasses)
		{
			GraphBuilder.UseExternalAccessMode(Buffer, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask, ERHIPipeline::All);
		}

		if (TestGraph.bCopySourceAccessAfterEarlyPasses)
		{
			GraphBuilder.UseExternalAccessMode(Buffer, ERHIAccess::CopySrc, ERHIPipeline::Graphics);
		}

		if (TestGraph.bAsyncReadAfterExternalAccess)
		{
			GraphBuilder.UseExternalAccessMode(Buffer, ERHIAccess::SRVCompute, ERHIPipeline::All);

			// An async compute read in external access mode adds no transition, so it sees the state the access mode left.
			FRDGBufferDesc DestinationDesc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
			DestinationDesc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBufferRef Destination = GraphBuilder.CreateBuffer(DestinationDesc, TEXT("EarlyAsyncComputeTest.AsyncReadAfterExternalAccess"));
			MemcpyResource(GraphBuilder, Destination, Buffer, { NumValues, 0, 0 });
			AddReadbackPass(GraphBuilder, Result.AsyncReadback.Get(), Destination);
		}

		if (TestGraph.bAsyncReadOfExternalAccess)
		{
			check(GraphicsExternalAccessBuffer);
			FRDGBufferDesc DestinationDesc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
			DestinationDesc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBufferRef Destination = GraphBuilder.CreateBuffer(DestinationDesc, TEXT("EarlyAsyncComputeTest.ExternalAccessRead"));
			MemcpyResource(GraphBuilder, Destination, GraphicsExternalAccessBuffer, { NumValues, 0, 0 }, ERDGPassFlags::AsyncCompute);
			AddReadbackPass(GraphBuilder, Result.AsyncReadback.Get(), Destination);
		}

		if (TestGraph.bExternalAccessAfterHandoff)
		{
			GraphBuilder.UseExternalAccessMode(GraphBuilder.RegisterExternalBuffer(HandedOffBuffer), ERHIAccess::SRVCompute, TestGraph.ExternalAccessAfterHandoffPipelines);
		}

		if (TestGraph.bExternalAccessOnAllocated)
		{
			GraphBuilder.UseExternalAccessMode(GraphBuilder.RegisterExternalBuffer(AllocatedBuffer), ERHIAccess::SRVCompute, ERHIPipeline::All);
		}

		if (!TestGraph.bNoForkPoint)
		{
			GraphBuilder.SetEarlyAsyncComputeForkPoint();
		}

		ExecuteAndCountStatuses(GraphBuilder, Result.StatusDeltas);

		if (HandedOffBuffer)
		{
			FRHIBuffer* HandedOffRHI = HandedOffBuffer->GetRHI();
			RHICmdList.EnqueueLambda([&Result, HandedOffRHI](FRHICommandListImmediate& RHICmdListLambda)
			{
				Result.HandedOffAccessAfterGraph = HandedOffRHI->GetTrackedAccess_Unsafe();
				Result.HandedOffPipelinesAfterGraph = RHICmdListLambda.GetContext().GetTrackedPipelines(HandedOffRHI);
			});
		}

		// The graph's handoff and epilogue set the tracked access on the RHI thread, before this lambda runs.
		FRHIBuffer* BufferRHI = (TestGraph.bFreshBuffer ? FreshBuffer : PooledBuffer)->GetRHI();
		RHICmdList.EnqueueLambda([&Result, BufferRHI](FRHICommandListImmediate&)
		{
			Result.AccessAfterGraph = BufferRHI->GetTrackedAccess_Unsafe();
		});

		// Passes stay allocated until the builder is destroyed, so the compiled join can be inspected here.
		if (GraphicsReadPass)
		{
			const FRDGPassHandle JoinPass = ReadbackPass->GetGraphicsJoinPass();
			Result.JoinPassIndex = JoinPass.IsValid() ? JoinPass.GetIndex() : MAX_uint32;
			Result.GraphicsReadPassIndex = GraphicsReadPass->GetHandle().GetIndex();
		}

		if (IndependentPass)
		{
			const FRDGPassHandle JoinPass = ReadbackPass->GetGraphicsJoinPass();
			Result.JoinPassIndex = JoinPass.IsValid() ? JoinPass.GetIndex() : MAX_uint32;
			Result.IndependentPassIndex = IndependentPass->GetHandle().GetIndex();
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphEarlyAsyncComputeTest,
	"System.RenderCore.RDG.EarlyAsyncCompute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphEarlyAsyncComputeTest::RunTest(const FString& Parameters)
{
	using namespace UE::RDG::EarlyAsyncComputeTests;

	if (!IsEarlyAsyncComputeEnabled(GMaxRHIShaderPlatform))
	{
		AddInfo(TEXT("Skipping early async compute test: r.RDG.EarlyAsyncCompute is off or unsupported by the RHI."));
		return true;
	}

	const bool bCullPasses = GRDGCullPasses > 0;
	const bool bReservedCommitOnAsyncCompute = IsReservedCommitOnAsyncComputeSupported();

	constexpr ERDGEarlyAsyncComputeStatus NotHandedOff = ERDGEarlyAsyncComputeStatus::NotHandedOff;
	constexpr ERDGEarlyAsyncComputeStatus NewAllocation = ERDGEarlyAsyncComputeStatus::NewAllocation;
	constexpr ERDGEarlyAsyncComputeStatus GraphicsAccess = ERDGEarlyAsyncComputeStatus::GraphicsAccess;

	/**
	 * One buffer across graphs: the first graph follows one with the feature off, later graphs run early only after a handoff.
	 * Every graph reads the buffer back on async compute, together with the passes producing it.
	 * The rows are constant data: initializing them field by field makes optimized builds with debug info compile for minutes.
	 * Expectations assume pass culling and reserved commits on async compute.
	 */
	static constexpr FTestGraph Graphs[] =
	{
		{ .Value = 0x11111111, .ExpectedHoistedPasses = 0, .bFeatureOffBefore = true, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = NewAllocation },
		{ .Value = 0x22222222, .ExpectedHoistedPasses = 2 },
		{ .Value = 0x33333333, .ExpectedHoistedPasses = 2 },
		{ .Value = 0x44444444, .bWriteBeforeEarlyPass = true, .ExpectedHoistedPasses = 0, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = GraphicsAccess },
		{ .Value = 0x55555555, .ExpectedHoistedPasses = 2 },
		{ .Value = 0x66666666, .bCheckDependentJoin = true, .ExpectedHoistedPasses = 2 },
		{ .Value = 0x77777777, .ExpectedHoistedPasses = 2, .FinalAccess = ERHIAccess::CopySrc },
		// A read-only final access that early passes can read is handed off and kept, also when the early passes wait.
		{ .Value = 0x88888888, .ExpectedHoistedPasses = 0, .FinalAccess = ERHIAccess::SRVCompute | ERHIAccess::CopySrc, .ExpectedAccessAfterGraph = ERHIAccess::SRVCompute | ERHIAccess::CopySrc, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = NotHandedOff },
		{ .Value = 0x7a7a7a7a, .ExpectedHoistedPasses = 2, .FinalAccess = ERHIAccess::SRVCompute | ERHIAccess::CopySrc, .ExpectedAccessAfterGraph = ERHIAccess::SRVCompute | ERHIAccess::CopySrc },
		{ .Value = 0x8c8c8c8c, .ExpectedHoistedPasses = 2 },
		// Setup tasks don't hold the early passes back.
		{ .Value = 0x99999999, .bCheckDependentJoin = true, .ExpectedHoistedPasses = 2, .bGraphicsSetupTask = true },
		{ .Value = 0xbbbbbbbb, .ExpectedHoistedPasses = 2, .bComputeSetupTask = true },
		{ .Value = 0xaaaaaaaa, .ExpectedHoistedPasses = 2 },
		// Uploads read early: the first allocates (or reuses) a pool buffer, the second reuses the one the first handed off.
		{ .Value = 0xcccccccc, .ExpectedHoistedPasses = 2, .bCopyFromUpload = true },
		{ .Value = 0xdddddddd, .ExpectedHoistedPasses = 2, .bCopyFromUpload = true },
		{ .Value = 0xeeeeeeee, .ExpectedHoistedPasses = 3, .bCopyFromConvertedBuffer = true },
		// An upload to a buffer converted to external is ordered before the early pass that reads it.
		{ .Value = 0xe1e1e1e1, .ExpectedHoistedPasses = 2, .bCopyFromConvertedUpload = true },
		// A graph that registers the buffer without using it keeps it handed off.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bRegisterOnly = true },
		{ .Value = 0xf0f0f0f0, .ExpectedHoistedPasses = 2 },
		// A buffer converted to external but not used is handed off to the next graph.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bAllocateOnly = true },
		{ .Value = 0x0f0f0f0f, .ExpectedHoistedPasses = 3, .bCopyFromAllocated = true },
		// A buffer allocated for early work and left in external access mode is handed off by the graph that allocates it. Its async compute
		// access mode transition runs early.
		{ .Value = 0, .ExpectedHoistedPasses = 1, .bAllocateOnly = true, .bExternalAccessAfterAllocation = true },
		{ .Value = 0x1f1f1f1f, .ExpectedHoistedPasses = 3, .bCopyFromAllocated = true },
		// Also when a graphics pass writes it before external access mode. The async compute access mode pass then waits for that write at the
		// end of the graph, which holds back no early work.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bAllocateOnly = true, .bExternalAccessAfterAllocation = true, .bWriteAfterAllocation = true, .bExpectNoReportedWait = true },
		{ .Value = 0x4b4b4b4b, .ExpectedHoistedPasses = 3, .bCopyFromAllocated = true },
		{ .Value = 0x2d2d2d2d, .ExpectedHoistedPasses = 3, .bConvertBeforeEarlyPass = true },
		{ .Value = 0x3c3c3c3c, .ExpectedHoistedPasses = 3, .bConvertBeforeEarlyPass = true },
		// Copy passes run early on the async compute pipe.
		{ .Value = 0x7b7b7b7b, .ExpectedHoistedPasses = 3, .bCopyBufferRegion = true },
		// An upload without a pass writes the buffer on the graphics pipe, so the next graph can't run early.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bUploadOnly = true },
		{ .Value = 0x5a5a5a5a, .ExpectedHoistedPasses = 0, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = NotHandedOff },
		{ .Value = 0xa5a5a5a5, .ExpectedHoistedPasses = 2 },
		{ .Value = 0xc3c3c3c3, .ExpectedHoistedPasses = 0, .bPropagatedDemotion = true, .ExpectedQueueOrderPasses = 2, .ExpectedDemotion = GraphicsAccess },
		{ .Value = 0x69696969, .ExpectedHoistedPasses = 2 },
		// Graph-created buffers accessed early reuse their memory in steady state, transient or pooled.
		{ .Value = 0x12121212, .ExpectedHoistedPasses = 3, .bCopyFromGraphCreated = true },
		{ .Value = 0x23232323, .ExpectedHoistedPasses = 3, .bCopyFromGraphCreated = true },
		{ .Value = 0x34343434, .ExpectedHoistedPasses = 3, .bCopyFromGraphCreated = true, .bExpectGraphCreatedRecycled = true },
		// A graph without early passes in between doesn't hold back the next graph's early passes.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bInOrderGraphCreatedOnly = true },
		{ .Value = 0x45454545, .ExpectedHoistedPasses = 3, .bCopyFromGraphCreated = true },
		// A graph with the feature off invalidates every handoff.
		{ .Value = 0x56565656, .ExpectedHoistedPasses = 0, .bFeatureOffBefore = true, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = NotHandedOff },
		{ .Value = 0x67676767, .ExpectedHoistedPasses = 2 },
		// Accesses outside of graphs aren't tracked, so early passes wait for buffers allocated outside of them.
		// Validation doesn't report allocation waits per pass.
		{ .Value = 0x78787878, .ExpectedHoistedPasses = 0, .bCopyFromNewPoolBuffer = true, .ExpectedQueueOrderPasses = 2, .ExpectedDemotion = NewAllocation },
		// Also for a buffer created outside of the pool, after a graph without a fork point used it on graphics and left it in external access mode.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bUnpooledBufferInOrderUse = true, .bNoForkPoint = true },
		{ .Value = 0x79797979, .ExpectedHoistedPasses = 0, .bCopyFromAllocated = true, .ExpectedQueueOrderPasses = 2, .ExpectedDemotion = NewAllocation },
		// A graph without early passes or a fork point, like a scene update without views, allocates and writes a buffer: handed off, never early.
		// The next graph reads it early and leaves it readable on every pipeline in external access mode, so its fork point hands it off again.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bAllocateOnly = true, .bWriteAfterAllocation = true, .bNoForkPoint = true, .bGraphOrder = true, .AllocatedSize = 3 * BufferSize },
		{ .Value = 0x5c5c5c5c, .ExpectedHoistedPasses = 4, .bCopyFromAllocated = true, .bExternalAccessOnAllocated = true },
		{ .Value = 0x6c6c6c6c, .ExpectedHoistedPasses = 3, .bCopyFromAllocated = true, .bExpectNoReportedWait = true },
		// The same for a buffer allocated outside of graphs: its first early use waits for the allocation, the next one doesn't wait.
		{ .Value = 0x7e7e7e7e, .ExpectedHoistedPasses = 0, .bCopyFromAllocated = true, .bAllocateOutsideGraph = true, .bExternalAccessOnAllocated = true, .AllocatedSize = 5 * BufferSize, .ExpectedQueueOrderPasses = 2, .ExpectedDemotion = NewAllocation },
		{ .Value = 0x8f8f8f8f, .ExpectedHoistedPasses = 3, .bCopyFromAllocated = true, .bExpectNoReportedWait = true },
		// A graph with a fork point hands off buffers that only in-order passes used, so the first early use doesn't wait.
		{ .Value = 0x89898989, .ExpectedHoistedPasses = 0, .bFreshBuffer = true, .bInOrderWrite = true },
		// A buffer handed off but not used early, readable on every pipeline in external access mode, is handed off again by an early graph.
		{ .Value = 0x8a8a8a8a, .ExpectedHoistedPasses = 3, .bExternalAccessAfterHandoff = true },
		// Readable only on graphics, it stays in external access mode.
		{ .Value = 0x9b9b9b9b, .ExpectedHoistedPasses = 2, .bExternalAccessAfterHandoff = true, .ExternalAccessAfterHandoffPipelines = ERHIPipeline::Graphics },
		// A read after the early passes in external access mode, when an early read is the buffer's first access (checked by RHI validation).
		{ .Value = 0x8b8b8b8b, .ExpectedHoistedPasses = 0, .bFreshBuffer = true, .bInOrderWrite = true },
		{ .Value = 0x8b8b8b8b, .ExpectedHoistedPasses = 2, .bFreshBuffer = true, .bAsyncReadAfterExternalAccess = true, .bNoEarlyWrite = true, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = ERDGEarlyAsyncComputeStatus::ExternalAccessMode },
		{ .Value = 0x9a9a9a9a, .ExpectedHoistedPasses = 2, .bFreshBuffer = true },
		// A graph without a fork point, like a scene capture between frames, hands off at its end what earlier graphs handed off.
		{ .Value = 0xabababab, .ExpectedHoistedPasses = 2 },
		{ .Value = 0xbcbcbcbc, .ExpectedHoistedPasses = 0, .bInOrderWrite = true, .bNoForkPoint = true },
		{ .Value = 0xcdcdcdcd, .ExpectedHoistedPasses = 2 },
		// A graph without early passes or a fork point, like a scene update without views, hands off at its end a buffer it leaves in external access mode.
		{ .Value = 0xbdbdbdbd, .ExpectedHoistedPasses = 0, .bInOrderWrite = true, .bNoForkPoint = true, .bGraphOrder = true, .bExternalAccessAfterEarlyPasses = true },
		{ .Value = 0xcececece, .ExpectedHoistedPasses = 2 },
		// The same with the graph overlapping the previous one.
		{ .Value = 0xdfdfdfdf, .ExpectedHoistedPasses = 0, .bInOrderWrite = true, .bNoForkPoint = true, .bExternalAccessAfterEarlyPasses = true },
		{ .Value = 0xe0e0e0e0, .ExpectedHoistedPasses = 2 },
		// A graph with default builder flags that copies the buffer on graphics hands it off again at its end.
		{ .Value = 0xe3e3e3e3, .ExpectedHoistedPasses = 2, .bInOrderReadBefore = true },
		// An async compute read of the access mode buffer sees the graphics write before it.
		{ .Value = 0xa3a3a3a3, .ExpectedHoistedPasses = 0, .bExternalAccessBeforeEarlyPass = true, .bAsyncReadOfExternalAccess = true, .ExpectedQueueOrderPasses = 4, .ExpectedDemotion = GraphicsAccess },
		// An access mode pass on async compute that waits for graphics work holds the early passes back.
		{ .Value = 0xdededede, .ExpectedHoistedPasses = 0, .bExternalAccessBeforeEarlyPass = true, .ExpectedQueueOrderPasses = 2, .ExpectedDemotion = GraphicsAccess },
		// A graphics read before the early pass holds it back, unless culling removes it. The buffer keeps the previous graph's value.
		{ .Value = 0xdededede, .ExpectedHoistedPasses = 1, .bUnusedReadBeforeEarlyPass = true },
		{ .Value = 0xfefefefe, .ExpectedHoistedPasses = 2 },
		// The async compute access mode pass after an early write doesn't wait for its graphics counterpart.
		{ .Value = 0x1f1f1f1f, .ExpectedHoistedPasses = 4, .bExternalAccessAfterEarlyWrite = true },
		// A handed-off buffer used in external access mode after its early passes doesn't hold them back, and is handed off again.
		{ .Value = 0x2e2e2e2e, .ExpectedHoistedPasses = 3, .bExternalAccessAfterEarlyPasses = true },
		{ .Value = 0x3d3d3d3d, .ExpectedHoistedPasses = 2 },
		{ .Value = 0x3b3b3b3b, .ExpectedHoistedPasses = 2 },
		// A buffer used as vertex streams outside of graphs stays readable as vertex streams after the handoff.
		{ .Value = 0x3e3e3e3e, .ExpectedHoistedPasses = 3, .bVertexStreamAccessAfterEarlyPasses = true },
		{ .Value = 0x3f3f3f3f, .ExpectedHoistedPasses = 2 },
		{ .Value = 0x4e4e4e4e, .ExpectedHoistedPasses = 3, .bFreshBuffer = true, .bVertexStreamAccessAfterEarlyPasses = true },
		// Early passes read what setup tasks write: in a new buffer, in the buffer handed off by the previous graph, and in a grown buffer.
		{ .Value = 0x4c4c4c4c, .ExpectedHoistedPasses = 2, .bSetupTaskUpload = true },
		{ .Value = 0x5b5b5b5b, .ExpectedHoistedPasses = 2, .bSetupTaskUpload = true },
		{ .Value = 0x6a6a6a6a, .ExpectedHoistedPasses = 2, .bSetupTaskUpload = true, .SetupUploadSize = 2 * BufferSize },
		// Graphics passes read what setup tasks write too.
		{ .Value = 0x7c7c7c7c, .ExpectedHoistedPasses = 0, .bSetupTaskUpload = true, .bGraphicsReadsSetupUpload = true, .ExpectedDemotion = GraphicsAccess },
		{ .Value = 0x8d8d8d8d, .ExpectedHoistedPasses = 2 },
		// A graphics read of a buffer early passes only read waits for them. The buffer keeps the previous graph's value.
		{ .Value = 0x8d8d8d8d, .ExpectedHoistedPasses = 1, .bGraphicsReadAfterEarlyRead = true },
		// Early passes read what scatter uploads write, in buffers earlier graphs are done with.
		{ .Value = 0x9e9e9e9e, .ExpectedHoistedPasses = 2, .bScatterUpload = true },
		{ .Value = 0xafafafaf, .ExpectedHoistedPasses = 2, .bScatterUpload = true },
		{ .Value = 0xb0b0b0b0, .ExpectedHoistedPasses = 2, .bScatterUpload = true },
		// Reserved commits run early where async compute supports them.
		{ .Value = 0xc1c1c1c1, .ExpectedHoistedPasses = 3, .bCopyFromReservedBuffer = true },
		// A buffer only written on graphics and then made readable outside of graphs on every pipeline is never early work, also in the next graph.
		// Readable on async compute, it's handed off.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bTerminalExternalAccess = true, .bExpectNoReportedWait = true },
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bTerminalExternalAccess = true, .bExpectNoReportedWait = true },
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bNoForkPoint = true, .bTerminalExternalAccess = true, .bExpectNoReportedWait = true },
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bNoForkPoint = true, .bTerminalExternalAccess = true, .bExpectNoReportedWait = true },
		// Async compute work after them that waits for graphics holds back no work tagged to run early, so it reports no wait.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bTerminalExternalAccess = true, .bUntaggedAsyncReadsGraphics = true, .bExpectNoReportedWait = true, .ExpectedDemotion = GraphicsAccess },
		// Untagged async compute work that waits for graphics doesn't report when tagged work before it already started early.
		{ .Value = 0, .ExpectedHoistedPasses = 1, .bUntaggedAsyncReadsGraphics = true, .TaggedPassNearUntagged = ETaggedPassNearUntagged::IndependentBefore, .bExpectNoReportedWait = true, .ExpectedDemotion = GraphicsAccess },
		// When it holds back work tagged to run early, the wait is reported: the access mode pass ahead of it waits for graphics, and both async passes follow it in queue order.
		{ .Value = 0x0b0b0b0b, .ExpectedHoistedPasses = 0, .bTerminalExternalAccess = true, .bUntaggedAsyncReadsGraphics = true, .TaggedPassNearUntagged = ETaggedPassNearUntagged::ReadsAfter, .ExpectedQueueOrderPasses = 2, .ExpectedDemotion = GraphicsAccess },
		// Without the access mode pass, the untagged pass is the first to wait: it reports when it holds back tagged work, and not otherwise.
		{ .Value = 0x0c0c0c0c, .ExpectedHoistedPasses = 0, .bUntaggedAsyncReadsGraphics = true, .TaggedPassNearUntagged = ETaggedPassNearUntagged::ReadsAfter, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = GraphicsAccess },
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bUntaggedAsyncReadsGraphics = true, .bExpectNoReportedWait = true, .ExpectedDemotion = GraphicsAccess },
		// Untagged independent async compute work after them holds back no work tagged to run early, so no wait is reported.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bTerminalExternalAccess = true, .bIndependentAsyncAfterTerminal = true, .bExpectNoReportedWait = true, .ExpectedDemotion = GraphicsAccess },
		// Async compute work after them that reads a buffer no earlier graph handed off can't start early either, so it isn't held back.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bTerminalExternalAccess = true, .bHistoryAsyncAfterTerminal = true, .bExpectNoReportedWait = true },
		// A pass reading a resource in external access mode waits. The copy reads the value the fresh buffer kept.
		{ .Value = 0x4e4e4e4e, .ExpectedHoistedPasses = 1, .bCopyFromExternalAccess = true, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = ERDGEarlyAsyncComputeStatus::ExternalAccessMode },
		// A terminal access mode tail on a buffer that wasn't handed off doesn't report the missing handoff either. The buffer was wanted early, so the graph end hands it off.
		{ .Value = 0, .ExpectedHoistedPasses = 0, .bFeatureOffBefore = true, .bTerminalExternalAccess = true, .bTerminalNotHandedOff = true, .bExpectNoReportedWait = true },
		// After the graph with the feature off the fresh buffer isn't handed off; its early passes hand it off.
		{ .Value = 0x5e5e5e5e, .ExpectedHoistedPasses = 0, .bFreshBuffer = true, .ExpectedQueueOrderPasses = 1, .ExpectedDemotion = NotHandedOff },
		// A graph without a fork point leaves a handed-off buffer in external access mode when that mode isn't a shader or vertex stream read.
		{ .Value = 0x6d6d6d6d, .ExpectedHoistedPasses = 0, .bFreshBuffer = true, .bInOrderWrite = true, .bNoForkPoint = true, .bCopySourceAccessAfterEarlyPasses = true },
	};

	if (!GRHIValidationEnabled)
	{
		AddWarning(TEXT("RHI validation is off, so the untagged rows don't check where transient memory is acquired."));
	}

	TArray<FTestGraphResult> Results;
	Results.SetNum(UE_ARRAY_COUNT(Graphs));

	++GTestRunIndex;
	FWaitReportCapture WaitReports;

	ENQUEUE_RENDER_COMMAND(ExecuteEarlyAsyncComputeGraphs)([&Results, &WaitReports](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBufferDesc Desc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
		Desc.Usage |= EBufferUsageFlags::SourceCopy | EBufferUsageFlags::VertexBuffer;
		const TRefCountPtr<FRDGPooledBuffer> PooledBuffer = AllocatePooledBuffer(Desc, TEXT("EarlyAsyncComputeTest"));

		FRDGBufferDesc FreshDesc = FRDGBufferDesc::CreateByteAddressDesc(BufferSize);
		FreshDesc.Usage |= EBufferUsageFlags::SourceCopy | EBufferUsageFlags::IndexBuffer;
		const TRefCountPtr<FRDGPooledBuffer> FreshBuffer = AllocatePooledBuffer(FreshDesc, TEXT("EarlyAsyncComputeTest.Fresh"));
		const TRefCountPtr<FRDGPooledBuffer> TerminalBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.Terminal"));
		const TRefCountPtr<FRDGPooledBuffer> HistoryBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("EarlyAsyncComputeTest.History"));
		TRefCountPtr<FRDGPooledBuffer> AllocatedBuffer;
		TRefCountPtr<FRDGPooledBuffer> SetupUploadBuffer;
		FRDGScatterUploadBuffer ScatterUploader;

		for (int32 GraphIndex = 0; GraphIndex < Results.Num(); ++GraphIndex)
		{
			const FTestGraph& TestGraph = Graphs[GraphIndex];
			FTestGraphResult& Result = Results[GraphIndex];

			if (TestGraph.ReadsBack())
			{
				Result.Readback = MakeUnique<FRHIGPUBufferReadback>(TEXT("EarlyAsyncComputeTest"));
			}

			if (TestGraph.bAsyncReadAfterExternalAccess || TestGraph.bAsyncReadOfExternalAccess)
			{
				Result.AsyncReadback = MakeUnique<FRHIGPUBufferReadback>(TEXT("EarlyAsyncComputeTest.AsyncRead"));
			}

			Result.FirstWaitReportIndex = WaitReports.Reports.Num();
			ExecuteTestGraph(RHICmdList, PooledBuffer, FreshBuffer, AllocatedBuffer, TerminalBuffer, HistoryBuffer, SetupUploadBuffer, ScatterUploader, TestGraph, Result);

			GLog->Flush();
			Result.NumWaitReports = WaitReports.Reports.Num() - Result.FirstWaitReportIndex;
		}

		ScatterUploader.Release();

		// Keep every graph in flight until all cross-graph ordering has been recorded.
		RHICmdList.SubmitAndBlockUntilGPUIdle();

		for (FTestGraphResult& Result : Results)
		{
			if (!Result.Readback)
			{
				continue;
			}

			const uint32* Data = static_cast<const uint32*>(Result.Readback->Lock(BufferSize));
			Result.ReadbackValue = Data[BufferSize / sizeof(uint32) - 1];
			Result.Readback->Unlock();
			Result.Readback.Reset();

			if (Result.AsyncReadback)
			{
				const uint32* AsyncData = static_cast<const uint32*>(Result.AsyncReadback->Lock(BufferSize));
				Result.AsyncReadbackValue = AsyncData[BufferSize / sizeof(uint32) - 1];
				Result.AsyncReadback->Unlock();
				Result.AsyncReadback.Reset();
			}
		}
	});

	FlushRenderingCommands();
	GLog->Flush();

	const auto IsExpectedPerPassWaitReport = [](ERDGEarlyAsyncComputeStatus Status)
	{
		switch (Status)
		{
		case ERDGEarlyAsyncComputeStatus::RenderTargetTexture:
		case ERDGEarlyAsyncComputeStatus::ExternalAccessMode:
		case ERDGEarlyAsyncComputeStatus::GraphicsAccess:
		case ERDGEarlyAsyncComputeStatus::NotHandedOff:
			return true;
		default:
			return false;
		}
	};

	if (GRDGValidation)
	{
		for (int32 StatusIndex = (int32)ERDGEarlyAsyncComputeStatus::Early + 1; StatusIndex < (int32)ERDGEarlyAsyncComputeStatus::Num; ++StatusIndex)
		{
			const ERDGEarlyAsyncComputeStatus Status = (ERDGEarlyAsyncComputeStatus)StatusIndex;

			if (IsExpectedPerPassWaitReport(Status))
			{
				continue;
			}

			const TCHAR* StatusText = LexToString(Status);
			const bool bReported = WaitReports.Reports.ContainsByPredicate([StatusText](const FString& Report) { return Report.Contains(StatusText); });
			TestFalse(FString::Printf(TEXT("WaitNotReported.%s"), StatusText), bReported);
		}
	}

	const FRHIViewableResource* PreviousGraphCreatedRHI = nullptr;

	for (int32 GraphIndex = 0; GraphIndex < Results.Num(); ++GraphIndex)
	{
		const FTestGraph& TestGraph = Graphs[GraphIndex];
		const FTestGraphResult& Result = Results[GraphIndex];
		const FString GraphName = FString::Printf(TEXT("Graph%d"), GraphIndex);

		// Without culling, the unused graphics read holds the early pass back. Without commits on async compute, no reserved buffer is copied.
		const bool bUnusedReadKept = TestGraph.bUnusedReadBeforeEarlyPass && !bCullPasses;
		const bool bReservedCopySkipped = TestGraph.bCopyFromReservedBuffer && !bReservedCommitOnAsyncCompute;
		const int32 ExpectedHoistedPasses = TestGraph.ExpectedHoistedPasses - (bUnusedReadKept || bReservedCopySkipped ? 1 : 0);
		const ERDGEarlyAsyncComputeStatus ExpectedDemotion = bUnusedReadKept ? GraphicsAccess : TestGraph.ExpectedDemotion;

		TestEqual(GraphName + TEXT(".HoistedPasses"), Result.StatusDeltas[(int32)ERDGEarlyAsyncComputeStatus::Early], ExpectedHoistedPasses);
		TestEqual(GraphName + TEXT(".QueueOrderPasses"), Result.StatusDeltas[(int32)ERDGEarlyAsyncComputeStatus::AsyncQueueOrder], TestGraph.ExpectedQueueOrderPasses);

		if (TestGraph.bCopyFromGraphCreated)
		{
			TestNotNull(GraphName + TEXT(".GraphCreatedAllocated"), Result.GraphCreatedRHI);

			if (TestGraph.bExpectGraphCreatedRecycled)
			{
				TestTrue(GraphName + TEXT(".GraphCreatedRecycled"), Result.GraphCreatedRHI == PreviousGraphCreatedRHI);
			}

			PreviousGraphCreatedRHI = Result.GraphCreatedRHI;
		}

		if (ExpectedDemotion != ERDGEarlyAsyncComputeStatus::None)
		{
			TestTrue(GraphName + TEXT(".DemotionReason"), Result.StatusDeltas[(int32)ExpectedDemotion] > 0);
		}

		if (GRDGValidation && TestGraph.bExpectNoReportedWait)
		{
			TestEqual(GraphName + TEXT(".NoReportedWait"), Result.NumWaitReports, 0);
		}

		if (TestGraph.bTerminalExternalAccess && !TestGraph.bTerminalNotHandedOff)
		{
			TestEqual(GraphName + TEXT(".TerminalHandedOff"), Result.AccessAfterGraph, ERHIAccess::SRVCompute);
		}

		if (TestGraph.bTerminalExternalAccess)
		{
			TestEqual(GraphName + TEXT(".TerminalExternalAccessOnAllPipelines"), Result.PipelinesAfterGraph, ERHIPipeline::All);
		}

		const bool bWaitReported = IsExpectedPerPassWaitReport(ExpectedDemotion) && !TestGraph.bExpectNoReportedWait;

		if (GRDGValidation && bWaitReported)
		{
			const TCHAR* StatusText = LexToString(ExpectedDemotion);
			const TConstArrayView<FString> GraphReports = MakeArrayView(WaitReports.Reports).Slice(Result.FirstWaitReportIndex, Result.NumWaitReports);
			const bool bReported = GraphReports.ContainsByPredicate([StatusText](const FString& Report) { return Report.Contains(StatusText); });
			TestTrue(GraphName + TEXT(".WaitReported"), bReported);
		}

		if (TestGraph.ReadsBack())
		{
			TestEqual(GraphName + TEXT(".ReadbackSeesEarlyWrite"), Result.ReadbackValue, TestGraph.Value);
		}

		if (TestGraph.bGraphicsReadAfterEarlyRead)
		{
			TestEqual(GraphName + TEXT(".EarlyJoinsAtGraphicsRead"), Result.JoinPassIndex, Result.GraphicsReadPassIndex);
		}

		if (TestGraph.bAsyncReadAfterExternalAccess)
		{
			TestEqual(GraphName + TEXT(".AsyncReadSeesEarlyWrite"), Result.AsyncReadbackValue, TestGraph.Value);
		}

		if (TestGraph.bAsyncReadOfExternalAccess)
		{
			TestEqual(GraphName + TEXT(".AsyncReadSeesPublishedWrite"), Result.AsyncReadbackValue, ~TestGraph.Value);
		}

		if (TestGraph.bExternalAccessAfterHandoff && TestGraph.ExternalAccessAfterHandoffPipelines == ERHIPipeline::All)
		{
			TestEqual(GraphName + TEXT(".HandedOffAgainAfterExternalAccess"), Result.HandedOffAccessAfterGraph, ERHIAccess::SRVCompute);
			TestEqual(GraphName + TEXT(".ReadableOnAllPipelinesAfterHandoff"), Result.HandedOffPipelinesAfterGraph, ERHIPipeline::All);
		}

		if (TestGraph.bExternalAccessAfterHandoff && TestGraph.ExternalAccessAfterHandoffPipelines == ERHIPipeline::Graphics)
		{
			TestEqual(GraphName + TEXT(".GraphicsExternalAccessKept"), Result.HandedOffAccessAfterGraph, ERHIAccess::SRVCompute);
			TestEqual(GraphName + TEXT(".GraphicsExternalAccessPipelinesKept"), Result.HandedOffPipelinesAfterGraph, ERHIPipeline::Graphics);
		}

		if (TestGraph.ExpectedAccessAfterGraph != ERHIAccess::Unknown)
		{
			TestEqual(GraphName + TEXT(".HandedOffInFinalAccess"), Result.AccessAfterGraph, TestGraph.ExpectedAccessAfterGraph);
		}

		if (TestGraph.bCopySourceAccessAfterEarlyPasses)
		{
			TestEqual(GraphName + TEXT(".CopySourceExternalAccessKept"), Result.AccessAfterGraph, ERHIAccess::CopySrc);
		}

		if (TestGraph.bVertexStreamAccessAfterEarlyPasses)
		{
			TestTrue(GraphName + TEXT(".HandoffReadableAsVertexStream"), EnumHasAllFlags(Result.AccessAfterGraph, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVCompute));
		}

		if (TestGraph.bAllocateOnly)
		{
			TestTrue(GraphName + TEXT(".HandoffReadable"), EnumHasAllFlags(Result.AccessAfterGraph, ERHIAccess::SRVCompute));
		}

		if (TestGraph.bCheckDependentJoin)
		{
			TestTrue(GraphName + TEXT(".EarlyJoins"), Result.JoinPassIndex != MAX_uint32);
			TestTrue(GraphName + TEXT(".EarlyJoinsAtDependentPass"), Result.JoinPassIndex > Result.IndependentPassIndex);
		}
	}

	return true;
}

namespace UE::RDG::EarlyAsyncComputeTests
{
	BEGIN_SHADER_PARAMETER_STRUCT(FClearTextureParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, Output)
	END_SHADER_PARAMETER_STRUCT()

	constexpr int32 TextureExtent = 64;

	struct FTextureTestGraph
	{
		uint32 Value = 0;
		bool bGraphCreated = false;
		bool bRenderTarget = false;
		bool bWriteBeforeEarlyPass = false;
		bool bExpectRecycled = false;
		bool bFreshTexture = false;
		bool bInOrderWrite = false;
		bool bExternalAccessBeforeEarlyPass = false;
		int32 ExpectedHoistedPasses = 0;
		ERDGEarlyAsyncComputeStatus ExpectedDemotion = ERDGEarlyAsyncComputeStatus::None;
		TUniquePtr<FRHIGPUTextureReadback> Readback;

		const FRHIViewableResource* TextureRHI = nullptr;
		int32 StatusDeltas[(int32)ERDGEarlyAsyncComputeStatus::Num] = {};
		uint32 ReadbackValue = 0;
		int32 NumWaitReports = 0;
	};

	FRDGTextureDesc CreateTestTextureDesc(ETextureCreateFlags ExtraFlags)
	{
		return FRDGTextureDesc::Create2D(FIntPoint(TextureExtent), PF_R32_UINT, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource | ExtraFlags);
	}

	void AddGraphicsClearTexturePass(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture, FTextureTestGraph& TestGraph, const TCHAR* Name)
	{
		FClearTextureParameters* PassParameters = GraphBuilder.AllocParameters<FClearTextureParameters>();
		PassParameters->Output = GraphBuilder.CreateUAV(Texture);

		GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, ERDGPassFlags::Compute,
			[PassParameters, &TestGraph](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				TestGraph.TextureRHI = PassParameters->Output->GetRHI()->GetResource();
				RHICmdList.ClearUAVUint(PassParameters->Output->GetRHI(), FUintVector4(TestGraph.Value));
			});
	}

	void AddClearTexturePass(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture, FTextureTestGraph& TestGraph, const TCHAR* Name)
	{
		FClearTextureParameters* PassParameters = GraphBuilder.AllocParameters<FClearTextureParameters>();
		PassParameters->Output = GraphBuilder.CreateUAV(Texture);

		GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers,
			[PassParameters, &TestGraph](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
			{
				TestGraph.TextureRHI = PassParameters->Output->GetRHI()->GetResource();
				RHICmdList.ClearUAVUint(PassParameters->Output->GetRHI(), FUintVector4(TestGraph.Value));
			});
	}

	void ExecuteTextureTestGraph(
		FRHICommandListImmediate& RHICmdList,
		const TRefCountPtr<IPooledRenderTarget>& ExternalTexture,
		const TRefCountPtr<IPooledRenderTarget>& RenderTargetTexture,
		const TRefCountPtr<IPooledRenderTarget>& FreshTexture,
		FTextureTestGraph& TestGraph)
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("EarlyAsyncComputeTest_%d_Texture%08x", GTestRunIndex, TestGraph.Value), ERDGBuilderFlags::ParallelSetup | ERDGBuilderFlags::ParallelCompile | ERDGBuilderFlags::EarlyAsyncCompute);
		FRDGTextureRef Texture = nullptr;

		if (TestGraph.bGraphCreated)
		{
			Texture = GraphBuilder.CreateTexture(CreateTestTextureDesc(ETextureCreateFlags::None), TEXT("EarlyAsyncComputeTest.GraphCreatedTexture"));
		}
		else if (TestGraph.bRenderTarget)
		{
			Texture = GraphBuilder.RegisterExternalTexture(RenderTargetTexture);
		}
		else
		{
			Texture = GraphBuilder.RegisterExternalTexture(TestGraph.bFreshTexture ? FreshTexture : ExternalTexture);
		}

		if (TestGraph.bWriteBeforeEarlyPass || TestGraph.bInOrderWrite)
		{
			AddGraphicsClearTexturePass(GraphBuilder, Texture, TestGraph, TEXT("GraphicsClearTexture"));
		}

		if (TestGraph.bExternalAccessBeforeEarlyPass)
		{
			FRDGTextureRef AccessModeTexture = GraphBuilder.CreateTexture(CreateTestTextureDesc(ETextureCreateFlags::None), TEXT("EarlyAsyncComputeTest.ExternalAccessTexture"));
			GraphBuilder.ConvertToExternalTexture(AccessModeTexture);
			AddGraphicsClearTexturePass(GraphBuilder, AccessModeTexture, TestGraph, TEXT("GraphicsClearExternalAccessTexture"));
			GraphBuilder.UseExternalAccessMode(AccessModeTexture, ERHIAccess::SRVMask, ERHIPipeline::All);
		}

		if (!TestGraph.bInOrderWrite)
		{
			AddClearTexturePass(GraphBuilder, Texture, TestGraph, TEXT("EarlyClearTexture"));
		}

		AddEnqueueCopyPass(GraphBuilder, TestGraph.Readback.Get(), Texture);
		GraphBuilder.SetEarlyAsyncComputeForkPoint();
		ExecuteAndCountStatuses(GraphBuilder, TestGraph.StatusDeltas);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphEarlyAsyncComputeTextureTest,
	"System.RenderCore.RDG.EarlyAsyncComputeTextures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphEarlyAsyncComputeTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::RDG::EarlyAsyncComputeTests;

	if (!IsEarlyAsyncComputeEnabled(GMaxRHIShaderPlatform))
	{
		AddInfo(TEXT("Skipping early async compute texture test: r.RDG.EarlyAsyncCompute is off or unsupported by the RHI."));
		return true;
	}

	const ERDGEarlyAsyncComputeStatus NewAllocation = ERDGEarlyAsyncComputeStatus::NewAllocation;
	const ERDGEarlyAsyncComputeStatus RenderTargetTexture = ERDGEarlyAsyncComputeStatus::RenderTargetTexture;

	FTextureTestGraph Graphs[] =
	{
		// One external texture across graphs: the first graph follows one with the feature off, later graphs run early after its handoff.
		{ .Value = 0x11111111, .ExpectedHoistedPasses = 0, .ExpectedDemotion = NewAllocation },
		{ .Value = 0x22222222, .ExpectedHoistedPasses = 1 },
		{ .Value = 0x33333333, .ExpectedHoistedPasses = 1 },
		{ .Value = 0x44444444, .bWriteBeforeEarlyPass = true, .ExpectedHoistedPasses = 0, .ExpectedDemotion = ERDGEarlyAsyncComputeStatus::GraphicsAccess },
		{ .Value = 0x55555555, .ExpectedHoistedPasses = 1 },
		// An access mode pass on async compute that waits for graphics work holds the early pass back.
		{ .Value = 0x5a5a5a5a, .bExternalAccessBeforeEarlyPass = true, .ExpectedHoistedPasses = 0, .ExpectedDemotion = ERDGEarlyAsyncComputeStatus::GraphicsAccess },
		// Render targets wait for graphics.
		{ .Value = 0x66666666, .bRenderTarget = true, .ExpectedHoistedPasses = 0, .ExpectedDemotion = RenderTargetTexture },
		{ .Value = 0x77777777, .bRenderTarget = true, .ExpectedHoistedPasses = 0, .ExpectedDemotion = RenderTargetTexture },
		// Graph-created textures accessed early come from the render target pool: handed off and reused by the next graph's early passes.
		{ .Value = 0x88888888, .bGraphCreated = true, .ExpectedHoistedPasses = 1 },
		{ .Value = 0x99999999, .bGraphCreated = true, .ExpectedHoistedPasses = 1 },
		{ .Value = 0xaaaaaaaa, .bGraphCreated = true, .bExpectRecycled = true, .ExpectedHoistedPasses = 1 },
		// A graph with a fork point hands off textures that only in-order passes used, so the first early use doesn't wait.
		{ .Value = 0xdddddddd, .bFreshTexture = true, .bInOrderWrite = true, .ExpectedHoistedPasses = 0 },
		{ .Value = 0xeeeeeeee, .bFreshTexture = true, .ExpectedHoistedPasses = 1 },
	};

	++GTestRunIndex;
	FWaitReportCapture WaitReports;

	ENQUEUE_RENDER_COMMAND(ExecuteEarlyAsyncComputeTextureGraphs)([&Graphs, &WaitReports](FRHICommandListImmediate& RHICmdList)
	{
		const TRefCountPtr<IPooledRenderTarget> ExternalTexture = AllocatePooledTexture(CreateTestTextureDesc(ETextureCreateFlags::None), TEXT("EarlyAsyncComputeTest.Texture"));
		const TRefCountPtr<IPooledRenderTarget> RenderTargetTexture = AllocatePooledTexture(CreateTestTextureDesc(ETextureCreateFlags::RenderTargetable), TEXT("EarlyAsyncComputeTest.RenderTarget"));
		const TRefCountPtr<IPooledRenderTarget> FreshTexture = AllocatePooledTexture(CreateTestTextureDesc(ETextureCreateFlags::None), TEXT("EarlyAsyncComputeTest.FreshTexture"));

		// New pooled textures count as handed off; a graph with the feature off invalidates that.
		{
			TGuardValue<int32> FeatureGuard(GRDGEarlyAsyncCompute, 0);
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("EarlyAsyncComputeTextureTest_FeatureOff"));
			GraphBuilder.Execute();
		}

		for (FTextureTestGraph& TestGraph : Graphs)
		{
			TestGraph.Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("EarlyAsyncComputeTextureTest"));

			const int32 NumReportsBefore = WaitReports.Reports.Num();
			ExecuteTextureTestGraph(RHICmdList, ExternalTexture, RenderTargetTexture, FreshTexture, TestGraph);

			GLog->Flush();
			TestGraph.NumWaitReports = WaitReports.Reports.Num() - NumReportsBefore;
		}

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		for (FTextureTestGraph& TestGraph : Graphs)
		{
			int32 RowPitchInPixels = 0;
			const uint32* Data = static_cast<const uint32*>(TestGraph.Readback->Lock(RowPitchInPixels));
			TestGraph.ReadbackValue = Data[0];
			TestGraph.Readback->Unlock();
			TestGraph.Readback.Reset();
		}
	});

	FlushRenderingCommands();

	int32 GraphIndex = 0;
	const FRHIViewableResource* PreviousTextureRHI = nullptr;

	for (const FTextureTestGraph& TestGraph : Graphs)
	{
		const FString GraphName = FString::Printf(TEXT("TextureGraph%d"), GraphIndex);
		++GraphIndex;

		TestEqual(GraphName + TEXT(".HoistedPasses"), TestGraph.StatusDeltas[(int32)ERDGEarlyAsyncComputeStatus::Early], TestGraph.ExpectedHoistedPasses);
		TestEqual(GraphName + TEXT(".ReadbackSeesEarlyWrite"), TestGraph.ReadbackValue, TestGraph.Value);

		if (TestGraph.ExpectedDemotion != ERDGEarlyAsyncComputeStatus::None)
		{
			TestTrue(GraphName + TEXT(".DemotionReason"), TestGraph.StatusDeltas[(int32)TestGraph.ExpectedDemotion] > 0);
		}

		if (GRDGValidation)
		{
			const bool bExpectsReportedWait = TestGraph.ExpectedDemotion == ERDGEarlyAsyncComputeStatus::RenderTargetTexture || TestGraph.ExpectedDemotion == ERDGEarlyAsyncComputeStatus::GraphicsAccess;
			TestEqual(GraphName + TEXT(".ReportedWait"), TestGraph.NumWaitReports > 0, bExpectsReportedWait);
		}

		if (TestGraph.bExpectRecycled)
		{
			TestTrue(GraphName + TEXT(".GraphCreatedRecycled"), TestGraph.TextureRHI == PreviousTextureRHI);
		}

		PreviousTextureRHI = TestGraph.TextureRHI;
	}

	return true;
}

namespace UE::RDG::AsyncComputeWithProducersTests
{
	using UE::RDG::EarlyAsyncComputeTests::BufferSize;
	using UE::RDG::EarlyAsyncComputeTests::FCopyParameters;

	BEGIN_SHADER_PARAMETER_STRUCT(FSplitParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, Input)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, Output)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, SecondOutput)
	END_SHADER_PARAMETER_STRUCT()

	enum class EPassKind : uint8
	{
		Compute,
		Graphics,
		Tagged
	};

	FRDGBufferRef CreateTestBuffer(FRDGBuilder& GraphBuilder, const TCHAR* Name)
	{
		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), Name);
		GraphBuilder.ConvertToExternalBuffer(Buffer);
		return Buffer;
	}

	// Reads Input when it's set and writes Output; the lambdas record nothing, so only the decisions are tested.
	FRDGPassRef AddTestPass(FRDGBuilder& GraphBuilder, const TCHAR* Name, EPassKind Kind, FRDGBufferRef Input, FRDGBufferRef Output)
	{
		FCopyParameters* PassParameters = GraphBuilder.AllocParameters<FCopyParameters>();
		PassParameters->Input = Input ? GraphBuilder.CreateSRV(Input) : nullptr;
		PassParameters->Output = Output ? GraphBuilder.CreateUAV(Output) : nullptr;

		if (Kind == EPassKind::Graphics)
		{
			return GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, ERDGPassFlags::Compute,
				[](FRDGAsyncTask, FRHICommandList&)
				{
				});
		}

		const ERDGPassFlags PassFlags = Kind == EPassKind::Tagged ? ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers : ERDGPassFlags::Compute;

		return GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, PassFlags,
			[](FRDGAsyncTask, FRHIComputeCommandList&)
			{
			});
	}

	FRDGPassRef AddSplitPass(FRDGBuilder& GraphBuilder, const TCHAR* Name, ERDGPassFlags PassFlags, FRDGBufferRef Input, FRDGBufferRef Output, FRDGBufferRef SecondOutput)
	{
		FSplitParameters* PassParameters = GraphBuilder.AllocParameters<FSplitParameters>();
		PassParameters->Input = GraphBuilder.CreateSRV(Input);
		PassParameters->Output = GraphBuilder.CreateUAV(Output);
		PassParameters->SecondOutput = GraphBuilder.CreateUAV(SecondOutput);

		return GraphBuilder.AddPass(RDG_EVENT_NAME("%s", Name), PassParameters, PassFlags,
			[](FRDGAsyncTask, FRHIComputeCommandList&)
			{
			});
	}

	struct FPassExpectation
	{
		FRDGPassRef Pass = nullptr;
		bool bAsyncCompute = false;
	};

	bool CheckPipelines(FAutomationTestBase& Test, const TCHAR* CaseName, TConstArrayView<FPassExpectation> Expectations)
	{
		bool bPassed = true;

		for (const FPassExpectation& Expectation : Expectations)
		{
			const FString Name = FString::Printf(TEXT("%s.%s.AsyncCompute"), CaseName, Expectation.Pass->GetName());
			bPassed &= Test.TestEqual(Name, Expectation.Pass->IsAsyncCompute(), Expectation.bAsyncCompute);
		}

		return bPassed;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphAsyncComputeWithProducersTest,
	"System.RenderCore.RDG.AsyncComputeWithProducers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphAsyncComputeWithProducersTest::RunTest(const FString& Parameters)
{
	using namespace UE::RDG::AsyncComputeWithProducersTests;

	// Forced async compute moves untagged compute passes too.
	if (!IsAsyncComputeSupported(GMaxRHIShaderPlatform) || GRDGAsyncCompute != RDG_ASYNC_COMPUTE_ENABLED || GRDGImmediateMode)
	{
		AddInfo(TEXT("Skipping async compute with producers test: async compute is unsupported, disabled or forced."));
		return true;
	}

	ENQUEUE_RENDER_COMMAND(ExecuteAsyncComputeWithProducersGraphs)([this](FRHICommandListImmediate& RHICmdList)
	{
		const EPassKind Compute = EPassKind::Compute;
		const EPassKind Graphics = EPassKind::Graphics;
		const EPassKind Tagged = EPassKind::Tagged;
		const FRDGBufferRef NoInput = nullptr;

		// A private producer chain moves with the tagged pass.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_Chain"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGBufferRef D = CreateTestBuffer(GraphBuilder, TEXT("D"));
			FRDGPassRef First = AddTestPass(GraphBuilder, TEXT("First"), Compute, NoInput, A);
			FRDGPassRef Second = AddTestPass(GraphBuilder, TEXT("Second"), Compute, A, B);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, B, C);
			FRDGPassRef Reader = AddTestPass(GraphBuilder, TEXT("GraphicsReader"), Graphics, C, D);
			GraphBuilder.Execute();
			CheckPipelines(*this, TEXT("Chain"), { { First, true }, { Second, true }, { Leaf, true }, { Reader, false } });
		}

		// A producer whose output a pass outside reads before the tagged pass stays, and its own producers aren't visited through it.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_OutsideReader"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGBufferRef D = CreateTestBuffer(GraphBuilder, TEXT("D"));
			FRDGPassRef First = AddTestPass(GraphBuilder, TEXT("First"), Compute, NoInput, A);
			FRDGPassRef Shared = AddTestPass(GraphBuilder, TEXT("Shared"), Compute, A, B);
			FRDGPassRef Outside = AddTestPass(GraphBuilder, TEXT("OutsideReader"), Graphics, B, D);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, B, C);
			GraphBuilder.Execute();
			CheckPipelines(*this, TEXT("OutsideReader"), { { First, false }, { Shared, false }, { Leaf, true }, { Outside, false } });
		}

		// An outside reader after a moved write doesn't keep an earlier writer of the resource.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_OutsideReaderAfterMovedWrite"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGPassRef Clear = AddTestPass(GraphBuilder, TEXT("Clear"), Compute, NoInput, A);
			FRDGPassRef Writer = AddTestPass(GraphBuilder, TEXT("Writer"), Tagged, NoInput, A);
			FRDGPassRef Outside = AddTestPass(GraphBuilder, TEXT("OutsideReader"), Graphics, A, B);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, A, C);
			GraphBuilder.Execute();
			CheckPipelines(*this, TEXT("OutsideReaderAfterMovedWrite"), { { Clear, true }, { Writer, true }, { Outside, false }, { Leaf, true } });
		}

		// Passes outside that access the output after the tagged pass wait for it and don't keep the producer.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_LaterConsumers"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGPassRef Producer = AddTestPass(GraphBuilder, TEXT("Producer"), Compute, NoInput, A);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, A, B);
			FRDGPassRef LaterReader = AddTestPass(GraphBuilder, TEXT("LaterReader"), Graphics, A, C);
			FRDGPassRef LaterWriter = AddTestPass(GraphBuilder, TEXT("LaterWriter"), Compute, NoInput, A);
			GraphBuilder.Execute();
			CheckPipelines(*this, TEXT("LaterConsumers"), { { Producer, true }, { Leaf, true }, { LaterReader, false }, { LaterWriter, false } });
			TestTrue(TEXT("LaterConsumers.JoinBeforeLaterReader"), Producer->GetGraphicsJoinPass() <= LaterReader->GetHandle());
			TestTrue(TEXT("LaterConsumers.JoinBeforeLaterWriter"), Leaf->GetGraphicsJoinPass() <= LaterWriter->GetHandle());
		}

		// A producer shared by two tagged passes moves; a producer whose lambda takes a graphics command list stays.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_SharedAndGraphics"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGBufferRef D = CreateTestBuffer(GraphBuilder, TEXT("D"));
			FRDGBufferRef E = CreateTestBuffer(GraphBuilder, TEXT("E"));
			FRDGPassRef GraphicsProducer = AddTestPass(GraphBuilder, TEXT("GraphicsProducer"), Graphics, NoInput, D);
			FRDGPassRef Shared = AddTestPass(GraphBuilder, TEXT("Shared"), Compute, D, A);
			FRDGPassRef LeafB = AddTestPass(GraphBuilder, TEXT("LeafB"), Tagged, A, B);
			FRDGPassRef LeafC = AddTestPass(GraphBuilder, TEXT("LeafC"), Tagged, A, C);
			FRDGPassRef LeafE = AddTestPass(GraphBuilder, TEXT("LeafE"), Tagged, C, E);
			GraphBuilder.Execute();
			CheckPipelines(*this, TEXT("SharedAndGraphics"), { { GraphicsProducer, false }, { Shared, true }, { LeafB, true }, { LeafC, true }, { LeafE, true } });
		}

		// A moved write waits for an earlier graphics read, and a later graphics write waits for a moved read.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_WriteAfterRead"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGBufferRef D = CreateTestBuffer(GraphBuilder, TEXT("D"));
			FRDGBufferRef X = CreateTestBuffer(GraphBuilder, TEXT("X"));
			FRDGPassRef EarlierReader = AddTestPass(GraphBuilder, TEXT("EarlierReader"), Graphics, A, C);
			FRDGPassRef Producer = AddTestPass(GraphBuilder, TEXT("Producer"), Compute, NoInput, A);
			FRDGPassRef LeafA = AddTestPass(GraphBuilder, TEXT("LeafA"), Tagged, A, B);
			FRDGPassRef LeafX = AddTestPass(GraphBuilder, TEXT("LeafX"), Tagged, X, D);
			FRDGPassRef LaterWriter = AddTestPass(GraphBuilder, TEXT("LaterWriter"), Graphics, NoInput, X);
			GraphBuilder.Execute();

			if (CheckPipelines(*this, TEXT("WriteAfterRead"), { { EarlierReader, false }, { Producer, true }, { LeafA, true }, { LeafX, true }, { LaterWriter, false } }))
			{
				TestTrue(TEXT("WriteAfterRead.ForkAfterEarlierReader"), Producer->GetGraphicsForkPass() >= EarlierReader->GetHandle());
				TestTrue(TEXT("WriteAfterRead.JoinBeforeLaterWriter"), LeafX->GetGraphicsJoinPass() <= LaterWriter->GetHandle());
			}
		}

		// Producers move when the tagged pass is set up, before culling resolves, so a culled tagged pass still moves them.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_Culled"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef Unused = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("Unused"));
			FRDGPassRef Producer = AddTestPass(GraphBuilder, TEXT("Producer"), Compute, NoInput, A);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, A, Unused);
			GraphBuilder.Execute();

			if (GRDGCullPasses > 0)
			{
				TestTrue(TEXT("Culled.LeafCulled"), Leaf->IsCulled());
				CheckPipelines(*this, TEXT("Culled"), { { Producer, true } });
			}
		}

		// Copy passes move with the passes around them.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_Copy"));
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGPassRef Producer = AddTestPass(GraphBuilder, TEXT("Producer"), Compute, NoInput, A);
			AddCopyBufferPass(GraphBuilder, B, A);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, B, C);
			GraphBuilder.Execute();

			CheckPipelines(*this, TEXT("Copy"), { { Producer, true }, { Leaf, true } });
		}

		// A pass tagged only when the graph overlaps earlier graphs moves with its producers, although a graphics pass before
		// the tagged pass reads one of its outputs.
		for (const ERDGBuilderFlags BuilderFlags : { ERDGBuilderFlags::ParallelSetup, ERDGBuilderFlags::ParallelSetup | ERDGBuilderFlags::EarlyAsyncCompute })
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_TaggedWhenEarly"), BuilderFlags);
			FRDGBufferRef A = CreateTestBuffer(GraphBuilder, TEXT("A"));
			FRDGBufferRef B = CreateTestBuffer(GraphBuilder, TEXT("B"));
			FRDGBufferRef C = CreateTestBuffer(GraphBuilder, TEXT("C"));
			FRDGBufferRef D = CreateTestBuffer(GraphBuilder, TEXT("D"));
			FRDGBufferRef E = CreateTestBuffer(GraphBuilder, TEXT("E"));
			FRDGPassRef Upload = AddTestPass(GraphBuilder, TEXT("Upload"), Compute, NoInput, A);
			FRDGPassRef Clear = AddTestPass(GraphBuilder, TEXT("Clear"), Compute, NoInput, E);

			const bool bEarly = GraphBuilder.IsEarlyAsyncComputeEnabled();
			const ERDGPassFlags EvaluatePassFlags = bEarly
				? ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers
				: ERDGPassFlags::Compute;

			FRDGPassRef Evaluate = AddSplitPass(GraphBuilder, TEXT("Evaluate"), EvaluatePassFlags, A, B, E);

			FRDGPassRef Outside = AddTestPass(GraphBuilder, TEXT("OutsideReader"), Graphics, E, D);
			FRDGPassRef Leaf = AddTestPass(GraphBuilder, TEXT("Leaf"), Tagged, B, C);
			GraphBuilder.Execute();

			const TCHAR* CaseName = bEarly ? TEXT("TaggedWhenEarly") : TEXT("UntaggedInOrder");
			CheckPipelines(*this, CaseName, { { Upload, bEarly }, { Clear, bEarly }, { Evaluate, bEarly }, { Outside, false }, { Leaf, true } });
		}

		// Inline setup tasks record on the caller's pipeline, allocated command lists start on graphics, and early async compute
		// routes tasks that take a compute command list to async compute.
		struct FSetupTaskCase
		{
			const TCHAR* Name = nullptr;
			ERDGBuilderFlags BuilderFlags = ERDGBuilderFlags::None;
			bool bComputeCommandList = false;
			ERHIPipeline ExpectedPipeline = ERHIPipeline::Graphics;
		};

		const FSetupTaskCase SetupTaskCases[] =
		{
			{ .Name = TEXT("SetupTask.InlineBase"), .bComputeCommandList = true, .ExpectedPipeline = ERHIPipeline::AsyncCompute },
			{ .Name = TEXT("SetupTask.InlineGraphics"), .ExpectedPipeline = ERHIPipeline::AsyncCompute },
			{ .Name = TEXT("SetupTask.Allocated"), .BuilderFlags = ERDGBuilderFlags::ParallelSetup, .bComputeCommandList = true },
			{ .Name = TEXT("SetupTask.InlineEarly"), .BuilderFlags = ERDGBuilderFlags::EarlyAsyncCompute, .bComputeCommandList = true, .ExpectedPipeline = ERHIPipeline::AsyncCompute },
		};

		for (const FSetupTaskCase& Case : SetupTaskCases)
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_%s", Case.Name), Case.BuilderFlags);
			const bool bParallelSetupGranted = GraphBuilder.IsParallelSetupEnabled() == EnumHasAnyFlags(Case.BuilderFlags, ERDGBuilderFlags::ParallelSetup);
			const bool bEarlyGranted = GraphBuilder.IsEarlyAsyncComputeEnabled() == EnumHasAnyFlags(Case.BuilderFlags, ERDGBuilderFlags::EarlyAsyncCompute);

			if (!bParallelSetupGranted || !bEarlyGranted)
			{
				GraphBuilder.Execute();
				AddInfo(FString::Printf(TEXT("Skipping %s: the builder configuration isn't available."), Case.Name));
				continue;
			}

			ERHIPipeline TaskPipeline = ERHIPipeline::None;

			// The caller records on async compute; the early case starts on graphics so routing is observable.
			const ERHIPipeline CallerPipeline = GraphBuilder.IsEarlyAsyncComputeEnabled() ? ERHIPipeline::Graphics : ERHIPipeline::AsyncCompute;

			{
				FRHICommandListScopedPipeline CallerScope(RHICmdList, CallerPipeline);

				if (Case.bComputeCommandList)
				{
					GraphBuilder.AddCommandListSetupTask([&TaskPipeline](FRHICommandListBase& RHICmdListTask)
					{
						TaskPipeline = RHICmdListTask.GetPipeline();
					});
				}
				else
				{
					GraphBuilder.AddCommandListSetupTask([&TaskPipeline](FRHICommandList& RHICmdListTask)
					{
						TaskPipeline = RHICmdListTask.GetPipeline();
					});
				}
			}

			GraphBuilder.Execute();

			TestTrue(FString::Printf(TEXT("%s.TaskPipeline"), Case.Name), TaskPipeline == Case.ExpectedPipeline);
		}

		// Generic lambdas compile although their bodies use graphics-only members, and record on the caller's pipeline.
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_SetupTask.Generic"), ERDGBuilderFlags::EarlyAsyncCompute);
			ERHIPipeline TaskPipeline = ERHIPipeline::None;
			FRHIPixelShader* BoundPixelShader = nullptr;

			GraphBuilder.AddCommandListSetupTask([&TaskPipeline, &BoundPixelShader](auto& RHICmdListTask)
			{
				BoundPixelShader = RHICmdListTask.GetBoundPixelShader();
				TaskPipeline = RHICmdListTask.GetPipeline();
			});

			GraphBuilder.Execute();

			TestTrue(TEXT("SetupTask.Generic.TaskPipeline"), TaskPipeline == ERHIPipeline::Graphics);
		}

		// Tasks are invoked as lvalues, so a functor callable only as an lvalue still routes to async compute.
		{
			struct FComputeSetupTask
			{
				ERHIPipeline* TaskPipeline = nullptr;

				void operator()(FRHIComputeCommandList& RHICmdListTask) &
				{
					*TaskPipeline = RHICmdListTask.GetPipeline();
				}
			};

			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("AsyncComputeWithProducers_SetupTask.LvalueFunctor"), ERDGBuilderFlags::EarlyAsyncCompute);
			const ERHIPipeline ExpectedPipeline = GraphBuilder.IsEarlyAsyncComputeEnabled() ? ERHIPipeline::AsyncCompute : ERHIPipeline::Graphics;
			ERHIPipeline TaskPipeline = ERHIPipeline::None;

			FComputeSetupTask SetupTask{ .TaskPipeline = &TaskPipeline };
			GraphBuilder.AddCommandListSetupTask(SetupTask);
			GraphBuilder.Execute();

			TestTrue(TEXT("SetupTask.LvalueFunctor.TaskPipeline"), TaskPipeline == ExpectedPipeline);
		}
	});

	FlushRenderingCommands();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRDGAllocationWaitRunTest, "System.RenderCore.RDG.EarlyAsyncComputeAllocationWaitRun", EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)

bool FRDGAllocationWaitRunTest::RunTest(const FString& Parameters)
{
	const auto CountReports = [](FRDGAllocationWaitRun& Run, uint32 FirstFrame, uint32 NumFrames, uint32 NumWaitsPerFrame)
	{
		int32 NumReports = 0;

		for (uint32 FrameOffset = 0; FrameOffset < NumFrames; ++FrameOffset)
		{
			for (uint32 WaitIndex = 0; WaitIndex < NumWaitsPerFrame; ++WaitIndex)
			{
				NumReports += AddAllocationWaitFrame(Run, FirstFrame + FrameOffset) ? 1 : 0;
			}
		}

		return NumReports;
	};

	{
		FRDGAllocationWaitRun Run;
		TestEqual(TEXT("WaitsInOneFrame"), CountReports(Run, 100, 1, 500), 0);
	}

	{
		FRDGAllocationWaitRun Run;
		TestEqual(TEXT("EightFrames"), CountReports(Run, 100, 8, 3), 1);
		TestEqual(TEXT("MoreWaitsInReportedFrame"), CountReports(Run, 107, 1, 3), 0);
		TestEqual(TEXT("NextEightFrames"), CountReports(Run, 108, 8, 1), 1);
	}

	{
		FRDGAllocationWaitRun Run;
		TestEqual(TEXT("SevenFrames"), CountReports(Run, 100, 7, 1), 0);
		TestEqual(TEXT("GapRestarts"), CountReports(Run, 108, 7, 1), 0);
		TestEqual(TEXT("EighthAfterGap"), CountReports(Run, 115, 1, 1), 1);
	}

	{
		FRDGAllocationWaitRun Run;
		TestEqual(TEXT("StartsAtFrameZero"), CountReports(Run, 0, 8, 1), 1);
	}

	{
		FRDGAllocationWaitRun Run;
		TestEqual(TEXT("FrameCounterWraps"), CountReports(Run, MAX_uint32 - 3, 8, 1), 1);
	}

	return true;
}

#endif
