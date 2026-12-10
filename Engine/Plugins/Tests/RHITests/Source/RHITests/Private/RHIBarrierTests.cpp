// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Stress tests for split barriers whose before-state is ERHIAccess::Unknown.
//
// Each iteration primes the shader caches by reading a buffer (PrimeCS), overwrites the buffer from a
// compute UAV dispatch (WriteCS), transitions it to SRVCompute and reads it back in another dispatch
// (VerifyCS) that counts elements still holding stale data. The transition under test is a split barrier
// (Begin/EndTransition) with an ERHIAccess::Unknown before-state, which is what RDG emits for the first use
// of an external resource in a graph. The RHI must resolve the real previous state (UAVCompute) from the
// resource's tracked access and emit the matching cache flush/invalidate.
//
// The hazard is tested in three shapes:
// - RHI: the split barrier is built directly with RHICreateTransition and Begin/EndTransition.
// - RDG: the write and the read are in separate graphs. This shape does not reproduce the hazard: RDG ends the
//   write graph with a transition to the buffer's epilogue access from the known UAVCompute state (RDG emits it
//   even for UAVCompute -> UAVCompute), and that transition carries the cache flush, so the Unknown -> SRVCompute
//   transition in the read graph has no pending write left to flush.
// - RawWriterToRDG: raw RHI code writes the buffer and leaves its tracked access at UAVCompute, and a later graph
//   reads it as its first use. No known-state transition follows the write, so the cache flush depends entirely
//   on the RHI resolving the Unknown before-state. This is the production shape of the hazard, for systems that
//   mix raw RHI and RDG work on the same buffer.
//
// These are stress tests, not proofs. A missing cache invalidate is only observable when stale lines from
// PrimeCS survive in cache until VerifyCS runs, which depends on the hardware, timing and scheduling, so the
// tests can pass with the bug present, and they cannot inspect the command stream. A mismatch, however, is
// a real missing-barrier bug. Each test also runs a control loop with a known UAVCompute before-state, which
// must pass on every RHI; a control failure means the harness itself is broken.

#include "RHIBarrierTests.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHITestsCommon.h"
#include "RHITransition.h"
#include "ShaderParameterStruct.h"

static constexpr uint32 BarrierTestNumElements = 16384;
static constexpr uint32 BarrierTestNumIterations = 512;

// ---- Shaders ----

class FBarrierTestShaderBase : public FGlobalShader
{
public:
	static constexpr uint32 ThreadGroupSize = 64;

	FBarrierTestShaderBase() = default;
	FBarrierTestShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

class FBarrierTestPrimeCS : public FBarrierTestShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FBarrierTestPrimeCS);
	SHADER_USE_PARAMETER_STRUCT(FBarrierTestPrimeCS, FBarrierTestShaderBase);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_SRV(Buffer<uint>, InBuffer)
		SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, ScratchBuffer)
		SHADER_PARAMETER(uint32, NumElements)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FBarrierTestPrimeCS, "/Plugin/RHITests/Private/TestBarrierUnknownBefore.usf", "PrimeCS", SF_Compute);

class FBarrierTestWriteCS : public FBarrierTestShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FBarrierTestWriteCS);
	SHADER_USE_PARAMETER_STRUCT(FBarrierTestWriteCS, FBarrierTestShaderBase);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_UAV(RWBuffer<uint>, OutBuffer)
		SHADER_PARAMETER(uint32, NumElements)
		SHADER_PARAMETER(uint32, Iteration)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FBarrierTestWriteCS, "/Plugin/RHITests/Private/TestBarrierUnknownBefore.usf", "WriteCS", SF_Compute);

class FBarrierTestVerifyCS : public FBarrierTestShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FBarrierTestVerifyCS);
	SHADER_USE_PARAMETER_STRUCT(FBarrierTestVerifyCS, FBarrierTestShaderBase);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_SRV(Buffer<uint>, InBuffer)
		SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, MismatchCount)
		SHADER_PARAMETER(uint32, NumElements)
		SHADER_PARAMETER(uint32, Iteration)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FBarrierTestVerifyCS, "/Plugin/RHITests/Private/TestBarrierUnknownBefore.usf", "VerifyCS", SF_Compute);

// The shaders bind raw RHI views so the RHI test can use them directly. The RDG passes declare their
// resources here instead, so that RDG owns every transition, and forward the views to the shaders.
BEGIN_SHADER_PARAMETER_STRUCT(FBarrierTestPrimePassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, ScratchBuffer)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FBarrierTestWritePassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutBuffer)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FBarrierTestVerifyPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, MismatchCount)
END_SHADER_PARAMETER_STRUCT()

// ---- Helpers ----

static FIntVector GetBarrierTestGroupCount()
{
	return FComputeShaderUtils::GetGroupCount(BarrierTestNumElements, FBarrierTestShaderBase::ThreadGroupSize);
}

static void DispatchPrime(FRHIComputeCommandList& RHICmdList, FRHIShaderResourceView* InBufferSRV, FRHIUnorderedAccessView* ScratchBufferUAV)
{
	TShaderMapRef<FBarrierTestPrimeCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FBarrierTestPrimeCS::FParameters Parameters;
	Parameters.InBuffer = InBufferSRV;
	Parameters.ScratchBuffer = ScratchBufferUAV;
	Parameters.NumElements = BarrierTestNumElements;

	FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, GetBarrierTestGroupCount());
}

static void DispatchWrite(FRHIComputeCommandList& RHICmdList, FRHIUnorderedAccessView* OutBufferUAV, uint32 Iteration)
{
	TShaderMapRef<FBarrierTestWriteCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FBarrierTestWriteCS::FParameters Parameters;
	Parameters.OutBuffer = OutBufferUAV;
	Parameters.NumElements = BarrierTestNumElements;
	Parameters.Iteration = Iteration;

	FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, GetBarrierTestGroupCount());
}

static void DispatchVerify(FRHIComputeCommandList& RHICmdList, FRHIShaderResourceView* InBufferSRV, FRHIUnorderedAccessView* MismatchCountUAV, uint32 Iteration)
{
	TShaderMapRef<FBarrierTestVerifyCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FBarrierTestVerifyCS::FParameters Parameters;
	Parameters.InBuffer = InBufferSRV;
	Parameters.MismatchCount = MismatchCountUAV;
	Parameters.NumElements = BarrierTestNumElements;
	Parameters.Iteration = Iteration;

	FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, GetBarrierTestGroupCount());
}

static uint32 ReadbackMismatchCount(FRHICommandListImmediate& RHICmdList, FRHIGPUBufferReadback& Readback)
{
	constexpr bool bFlushResources = true;
	RHICmdList.SubmitAndBlockUntilGPUIdle(bFlushResources);

	const uint32 MismatchCount = *static_cast<const uint32*>(Readback.Lock(sizeof(uint32)));
	Readback.Unlock();
	return MismatchCount;
}

// Scratch output for PrimeCS, which only exists so that the prime reads cannot be optimized out.
static FUnorderedAccessViewRHIRef CreateScratchUAV(FRHICommandListBase& RHICmdList)
{
	const FRHIBufferCreateDesc ScratchBufferDesc =
		FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("SplitBarrierTest_Scratch"), FBarrierTestShaderBase::ThreadGroupSize)
		.AddUsage(EBufferUsageFlags::UnorderedAccess)
		.SetInitialState(ERHIAccess::UAVCompute);
	FBufferRHIRef ScratchBuffer = RHICmdList.CreateBuffer(ScratchBufferDesc);

	return RHICmdList.CreateUnorderedAccessView(
		ScratchBuffer,
		FRHIViewDesc::CreateBufferUAV()
			.SetType(FRHIViewDesc::EBufferType::Structured)
			.SetStride(sizeof(uint32))
			.SetNumElements(FBarrierTestShaderBase::ThreadGroupSize));
}

static bool ReportSplitBarrierResult(const TCHAR* TestName, uint32 HazardMismatchCount, uint32 ControlMismatchCount)
{
	const bool bResult = HazardMismatchCount == 0 && ControlMismatchCount == 0;
	if (bResult)
	{
		UE_LOGF(LogRHIUnitTestCommandlet, Display,
			"Test passed. \"%ls\" (%u iterations x %u elements; Unknown -> SRVCompute mismatches: 0; control UAVCompute -> SRVCompute mismatches: 0)",
			TestName, BarrierTestNumIterations, BarrierTestNumElements);
	}
	else
	{
		UE_LOGF(LogRHIUnitTestCommandlet, Error,
			"Test failed. \"%ls\" (%u iterations x %u elements; Unknown -> SRVCompute mismatches: %u; control UAVCompute -> SRVCompute mismatches: %u%ls)",
			TestName, BarrierTestNumIterations, BarrierTestNumElements, HazardMismatchCount, ControlMismatchCount,
			ControlMismatchCount != 0 ? TEXT("; a control failure indicates a harness bug") : TEXT(""));
	}
	return bResult;
}

// Runs the prime -> write -> transition -> verify loop on raw RHI resources and returns the number of stale reads.
// With bUnknownBefore the post-write transition is a split barrier from ERHIAccess::Unknown, otherwise it is a
// regular Transition() from the known UAVCompute state.
static uint32 RunSplitBarrierLoop_RHI(FRHICommandListImmediate& RHICmdList, bool bUnknownBefore)
{
	// SRVCompute initial state so the first transition in the loop starts from a known state.
	const FRHIBufferCreateDesc DataBufferDesc =
		FRHIBufferCreateDesc::Create(TEXT("SplitBarrierTest_Data"), BarrierTestNumElements * sizeof(uint32), 0, EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
		.SetInitialState(ERHIAccess::SRVCompute);
	FBufferRHIRef DataBuffer = RHICmdList.CreateBuffer(DataBufferDesc);

	FShaderResourceViewRHIRef DataSRV = RHICmdList.CreateShaderResourceView(
		DataBuffer,
		FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(PF_R32_UINT));

	FUnorderedAccessViewRHIRef DataUAV = RHICmdList.CreateUnorderedAccessView(
		DataBuffer,
		FRHIViewDesc::CreateBufferUAV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(PF_R32_UINT));

	FUnorderedAccessViewRHIRef ScratchUAV = CreateScratchUAV(RHICmdList);

	const FRHIBufferCreateDesc MismatchBufferDesc =
		FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("SplitBarrierTest_MismatchCount"), 1)
		.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::SourceCopy)
		.SetInitialState(ERHIAccess::UAVCompute);
	FBufferRHIRef MismatchBuffer = RHICmdList.CreateBuffer(MismatchBufferDesc);

	FUnorderedAccessViewRHIRef MismatchUAV = RHICmdList.CreateUnorderedAccessView(
		MismatchBuffer,
		FRHIViewDesc::CreateBufferUAV()
			.SetType(FRHIViewDesc::EBufferType::Structured)
			.SetStride(sizeof(uint32))
			.SetNumElements(1));

	RHICmdList.ClearUAVUint(MismatchUAV, FUintVector4(0));
	RHICmdList.Transition(FRHITransitionInfo(MismatchUAV, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute));

	// The scratch and mismatch UAVs are only updated with atomics, so the dispatches may overlap without UAV barriers.
	FRHIUnorderedAccessView* const OverlapUAVs[] = { ScratchUAV, MismatchUAV };
	RHICmdList.BeginUAVOverlap(OverlapUAVs);

	for (uint32 Iteration = 0; Iteration < BarrierTestNumIterations; ++Iteration)
	{
		DispatchPrime(RHICmdList, DataSRV, ScratchUAV);

		RHICmdList.Transition(FRHITransitionInfo(DataUAV, ERHIAccess::SRVCompute, ERHIAccess::UAVCompute));
		DispatchWrite(RHICmdList, DataUAV, Iteration);

		if (bUnknownBefore)
		{
			// Created without NoSplit, unlike Transition(), so RHIs that support split barriers take that path.
			const FRHITransitionInfo TransitionInfo(DataBuffer, ERHIAccess::Unknown, ERHIAccess::SRVCompute);
			const FRHITransition* Transition = RHICreateTransition(FRHITransitionCreateInfo(ERHIPipeline::Graphics, ERHIPipeline::Graphics, ERHITransitionCreateFlags::None, MakeArrayView(&TransitionInfo, 1)));
			RHICmdList.BeginTransition(Transition);
			RHICmdList.EndTransition(Transition);

			// Begin/EndTransition do not update the tracked access the way Transition() does.
			const FRHITrackedAccessInfo TrackedAccessInfo(DataBuffer, ERHIAccess::SRVCompute, ERHIPipeline::Graphics);
			RHICmdList.SetTrackedAccess(MakeArrayView(&TrackedAccessInfo, 1));
		}
		else
		{
			RHICmdList.Transition(FRHITransitionInfo(DataBuffer, ERHIAccess::UAVCompute, ERHIAccess::SRVCompute));
		}

		DispatchVerify(RHICmdList, DataSRV, MismatchUAV, Iteration);
	}

	RHICmdList.EndUAVOverlap(OverlapUAVs);
	RHICmdList.Transition(FRHITransitionInfo(MismatchUAV, ERHIAccess::UAVCompute, ERHIAccess::CopySrc));

	FRHIGPUBufferReadback Readback(TEXT("SplitBarrierTest_MismatchReadback"));
	Readback.EnqueueCopy(RHICmdList, MismatchBuffer, sizeof(uint32));

	return ReadbackMismatchCount(RHICmdList, Readback);
}

static void AddPrimePass(FRDGBuilder& GraphBuilder, FRDGBufferRef DataBuffer)
{
	FRDGBufferRef ScratchBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), FBarrierTestShaderBase::ThreadGroupSize), TEXT("SplitBarrierTest_Scratch"));

	FBarrierTestPrimePassParameters* PassParameters = GraphBuilder.AllocParameters<FBarrierTestPrimePassParameters>();
	PassParameters->InBuffer = GraphBuilder.CreateSRV(DataBuffer, PF_R32_UINT);
	PassParameters->ScratchBuffer = GraphBuilder.CreateUAV(ScratchBuffer);

	// The scratch output is never consumed, so the pass would otherwise be culled.
	GraphBuilder.AddPass(
		RDG_EVENT_NAME("SplitBarrierTest_Prime"),
		PassParameters,
		ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		[PassParameters](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
		{
			DispatchPrime(RHICmdList, PassParameters->InBuffer->GetRHI(), PassParameters->ScratchBuffer->GetRHI());
		});
}

static void AddWritePass(FRDGBuilder& GraphBuilder, FRDGBufferRef DataBuffer, uint32 Iteration)
{
	FBarrierTestWritePassParameters* PassParameters = GraphBuilder.AllocParameters<FBarrierTestWritePassParameters>();
	PassParameters->OutBuffer = GraphBuilder.CreateUAV(DataBuffer, PF_R32_UINT);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("SplitBarrierTest_Write"),
		PassParameters,
		ERDGPassFlags::Compute,
		[PassParameters, Iteration](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
		{
			DispatchWrite(RHICmdList, PassParameters->OutBuffer->GetRHI(), Iteration);
		});
}

static void AddVerifyPass(FRDGBuilder& GraphBuilder, FRDGBufferRef DataBuffer, FRDGBufferRef MismatchBuffer, uint32 Iteration)
{
	FBarrierTestVerifyPassParameters* PassParameters = GraphBuilder.AllocParameters<FBarrierTestVerifyPassParameters>();
	PassParameters->InBuffer = GraphBuilder.CreateSRV(DataBuffer, PF_R32_UINT);
	PassParameters->MismatchCount = GraphBuilder.CreateUAV(MismatchBuffer);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("SplitBarrierTest_Verify"),
		PassParameters,
		ERDGPassFlags::Compute,
		[PassParameters, Iteration](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
		{
			DispatchVerify(RHICmdList, PassParameters->InBuffer->GetRHI(), PassParameters->MismatchCount->GetRHI(), Iteration);
		});
}

// Allocates the data buffer and the mismatch counter for the loops that go through RDG, and zeroes the counter.
static void AllocateSplitBarrierPooledBuffers(FRHICommandListImmediate& RHICmdList, TRefCountPtr<FRDGPooledBuffer>& OutDataPooledBuffer, TRefCountPtr<FRDGPooledBuffer>& OutMismatchPooledBuffer)
{
	OutDataPooledBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), BarrierTestNumElements), TEXT("SplitBarrierTest_Data"));

	FRDGBufferDesc MismatchBufferDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1);
	MismatchBufferDesc.Usage |= EBufferUsageFlags::SourceCopy;
	OutMismatchPooledBuffer = AllocatePooledBuffer(MismatchBufferDesc, TEXT("SplitBarrierTest_MismatchCount"));

	FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SplitBarrierTest_Clear"));
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GraphBuilder.RegisterExternalBuffer(OutMismatchPooledBuffer)), 0u);
	GraphBuilder.Execute();
}

static uint32 ReadbackPooledMismatchCount(FRHICommandListImmediate& RHICmdList, const TRefCountPtr<FRDGPooledBuffer>& MismatchPooledBuffer)
{
	FRHIGPUBufferReadback Readback(TEXT("SplitBarrierTest_MismatchReadback"));
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SplitBarrierTest_Readback"));
		AddEnqueueCopyPass(GraphBuilder, &Readback, GraphBuilder.RegisterExternalBuffer(MismatchPooledBuffer), sizeof(uint32));
		GraphBuilder.Execute();
	}

	return ReadbackMismatchCount(RHICmdList, Readback);
}

// Runs the same loop through RDG and returns the number of stale reads. With bUnknownBefore each iteration uses two
// graphs: the write graph leaves the buffer in UAVCompute, and in the verify graph the read is the buffer's first use,
// so RDG has no previous state for it and emits a split Unknown -> SRVCompute transition. The control runs all three
// passes in one graph, where RDG knows the UAVCompute before-state.
static uint32 RunSplitBarrierLoop_RDG(FRHICommandListImmediate& RHICmdList, bool bUnknownBefore)
{
	TRefCountPtr<FRDGPooledBuffer> DataPooledBuffer;
	TRefCountPtr<FRDGPooledBuffer> MismatchPooledBuffer;
	AllocateSplitBarrierPooledBuffers(RHICmdList, DataPooledBuffer, MismatchPooledBuffer);

	for (uint32 Iteration = 0; Iteration < BarrierTestNumIterations; ++Iteration)
	{
		if (bUnknownBefore)
		{
			{
				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SplitBarrierTest_WriteGraph"));
				FRDGBufferRef DataBuffer = GraphBuilder.RegisterExternalBuffer(DataPooledBuffer);
				AddPrimePass(GraphBuilder, DataBuffer);
				AddWritePass(GraphBuilder, DataBuffer, Iteration);
				GraphBuilder.SetBufferAccessFinal(DataBuffer, ERHIAccess::UAVCompute);
				GraphBuilder.Execute();
			}

			{
				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SplitBarrierTest_VerifyGraph"));
				FRDGBufferRef DataBuffer = GraphBuilder.RegisterExternalBuffer(DataPooledBuffer);
				FRDGBufferRef MismatchBuffer = GraphBuilder.RegisterExternalBuffer(MismatchPooledBuffer);
				AddVerifyPass(GraphBuilder, DataBuffer, MismatchBuffer, Iteration);
				GraphBuilder.Execute();
			}
		}
		else
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SplitBarrierTest_ControlGraph"));
			FRDGBufferRef DataBuffer = GraphBuilder.RegisterExternalBuffer(DataPooledBuffer);
			FRDGBufferRef MismatchBuffer = GraphBuilder.RegisterExternalBuffer(MismatchPooledBuffer);
			AddPrimePass(GraphBuilder, DataBuffer);
			AddWritePass(GraphBuilder, DataBuffer, Iteration);
			AddVerifyPass(GraphBuilder, DataBuffer, MismatchBuffer, Iteration);
			GraphBuilder.Execute();
		}
	}

	return ReadbackPooledMismatchCount(RHICmdList, MismatchPooledBuffer);
}

// Runs the loop with the prime and the write on the raw command list and the verify in a graph, and returns the number
// of stale reads. The raw write leaves the buffer's tracked access at UAVCompute, and the read is the buffer's first use
// in the verify graph, so RDG emits a split Unknown -> SRVCompute transition with no known-state transition between it
// and the write. The control transitions the buffer back to SRVCompute on the raw command list before the graph, so the
// real previous state of the same Unknown -> SRVCompute transition is a read and nothing needs to be flushed.
static uint32 RunSplitBarrierLoop_RawWriterToRDG(FRHICommandListImmediate& RHICmdList, bool bUnknownBefore)
{
	TRefCountPtr<FRDGPooledBuffer> DataPooledBuffer;
	TRefCountPtr<FRDGPooledBuffer> MismatchPooledBuffer;
	AllocateSplitBarrierPooledBuffers(RHICmdList, DataPooledBuffer, MismatchPooledBuffer);

	FRHIBuffer* DataBuffer = DataPooledBuffer->GetRHI();
	FRHIShaderResourceView* DataSRV = DataPooledBuffer->GetOrCreateSRV(RHICmdList, FRHIBufferSRVCreateInfo(PF_R32_UINT));
	FRHIUnorderedAccessView* DataUAV = DataPooledBuffer->GetOrCreateUAV(RHICmdList, FRHIBufferUAVCreateInfo(PF_R32_UINT));
	FUnorderedAccessViewRHIRef ScratchUAV = CreateScratchUAV(RHICmdList);

	// The pooled buffer starts in its default state, and each iteration starts from SRVCompute.
	RHICmdList.Transition(FRHITransitionInfo(DataBuffer, ERHIAccess::Unknown, ERHIAccess::SRVCompute));

	// The scratch UAV is only updated with atomics, so the prime dispatches may overlap without UAV barriers.
	RHICmdList.BeginUAVOverlap(ScratchUAV);

	for (uint32 Iteration = 0; Iteration < BarrierTestNumIterations; ++Iteration)
	{
		DispatchPrime(RHICmdList, DataSRV, ScratchUAV);

		RHICmdList.Transition(FRHITransitionInfo(DataBuffer, ERHIAccess::SRVCompute, ERHIAccess::UAVCompute));
		DispatchWrite(RHICmdList, DataUAV, Iteration);

		if (!bUnknownBefore)
		{
			RHICmdList.Transition(FRHITransitionInfo(DataBuffer, ERHIAccess::UAVCompute, ERHIAccess::SRVCompute));
		}

		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SplitBarrierTest_VerifyGraph"));
		FRDGBufferRef DataRDGBuffer = GraphBuilder.RegisterExternalBuffer(DataPooledBuffer);
		FRDGBufferRef MismatchRDGBuffer = GraphBuilder.RegisterExternalBuffer(MismatchPooledBuffer);
		AddVerifyPass(GraphBuilder, DataRDGBuffer, MismatchRDGBuffer, Iteration);

		// The default epilogue access is SRVMask, which does not match the SRVCompute before-state of the next raw transition.
		GraphBuilder.SetBufferAccessFinal(DataRDGBuffer, ERHIAccess::SRVCompute);
		GraphBuilder.Execute();
	}

	RHICmdList.EndUAVOverlap(ScratchUAV);

	return ReadbackPooledMismatchCount(RHICmdList, MismatchPooledBuffer);
}

// ---- Tests ----

bool FRHIBarrierTests::Test_SplitBarrier_UnknownBeforeState_RHI(FRHICommandListImmediate& RHICmdList)
{
	const uint32 HazardMismatchCount = RunSplitBarrierLoop_RHI(RHICmdList, true);
	const uint32 ControlMismatchCount = RunSplitBarrierLoop_RHI(RHICmdList, false);
	return ReportSplitBarrierResult(TEXT("Split Barrier Unknown Before-State (RHI)"), HazardMismatchCount, ControlMismatchCount);
}

bool FRHIBarrierTests::Test_SplitBarrier_UnknownBeforeState_RDG(FRHICommandListImmediate& RHICmdList)
{
	const uint32 HazardMismatchCount = RunSplitBarrierLoop_RDG(RHICmdList, true);
	const uint32 ControlMismatchCount = RunSplitBarrierLoop_RDG(RHICmdList, false);
	return ReportSplitBarrierResult(TEXT("Split Barrier Unknown Before-State (RDG)"), HazardMismatchCount, ControlMismatchCount);
}

bool FRHIBarrierTests::Test_SplitBarrier_UnknownBeforeState_RawWriterToRDG(FRHICommandListImmediate& RHICmdList)
{
	const uint32 HazardMismatchCount = RunSplitBarrierLoop_RawWriterToRDG(RHICmdList, true);
	const uint32 ControlMismatchCount = RunSplitBarrierLoop_RawWriterToRDG(RHICmdList, false);
	return ReportSplitBarrierResult(TEXT("Split Barrier Unknown Before-State (Raw Writer To RDG)"), HazardMismatchCount, ControlMismatchCount);
}

bool FRHIBarrierTests::Test_AsyncToAllPipelines_ReadOnlyAccess(FRHICommandListImmediate& RHICmdList)
{
	if (!GSupportsEfficientAsyncCompute)
	{
		UE_LOGF(LogRHIUnitTestCommandlet, Display, "Skipping AsyncToAllPipelines_ReadOnlyAccess: async compute is not supported.");
		return true;
	}

	const FRHIBufferCreateDesc MainBufferDesc =
		FRHIBufferCreateDesc::CreateByteAddress(TEXT("AsyncToAllBarrierTest_MainBuffer"), sizeof(uint32) * 16, sizeof(uint32))
		.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::VertexBuffer | EBufferUsageFlags::SourceCopy)
		.SetInitialState(ERHIAccess::SRVCompute);
	FBufferRHIRef MainBuffer = RHICmdList.CreateBuffer(MainBufferDesc);
	FUnorderedAccessViewRHIRef MainBufferUAV = RHICmdList.CreateUnorderedAccessView(MainBuffer, FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Raw));

	const FRHIBufferCreateDesc SiblingBufferDesc =
		FRHIBufferCreateDesc::CreateByteAddress(TEXT("AsyncToAllBarrierTest_SiblingBuffer"), sizeof(uint32) * 16, sizeof(uint32))
		.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
		.SetInitialState(ERHIAccess::SRVCompute);
	FBufferRHIRef SiblingBuffer = RHICmdList.CreateBuffer(SiblingBufferDesc);
	FUnorderedAccessViewRHIRef SiblingBufferUAV = RHICmdList.CreateUnorderedAccessView(SiblingBuffer, FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Raw));

	const FRHITextureCreateDesc MainTextureDesc =
		FRHITextureCreateDesc::Create2D(TEXT("AsyncToAllBarrierTest_MainTexture"), 4, 4, PF_R32_UINT)
		.SetFlags(ETextureCreateFlags::UAV | ETextureCreateFlags::ShaderResource)
		.SetInitialState(ERHIAccess::SRVCompute);
	FTextureRHIRef MainTexture = RHICmdList.CreateTexture(MainTextureDesc);
	FUnorderedAccessViewRHIRef MainTextureUAV = RHICmdList.CreateUnorderedAccessView(MainTexture, FRHIViewDesc::CreateTextureUAV().SetDimensionFromTexture(MainTexture));

	const FRHITextureCreateDesc SiblingTextureDesc =
		FRHITextureCreateDesc::Create2D(TEXT("AsyncToAllBarrierTest_SiblingTexture"), 4, 4, PF_R32_UINT)
		.SetFlags(ETextureCreateFlags::UAV | ETextureCreateFlags::ShaderResource)
		.SetInitialState(ERHIAccess::SRVCompute);
	FTextureRHIRef SiblingTexture = RHICmdList.CreateTexture(SiblingTextureDesc);
	FUnorderedAccessViewRHIRef SiblingTextureUAV = RHICmdList.CreateUnorderedAccessView(SiblingTexture, FRHIViewDesc::CreateTextureUAV().SetDimensionFromTexture(SiblingTexture));

	struct FAsyncToAllCase
	{
		ERHIAccess BufferAccess;
		ERHIAccess TextureAccess;
		uint32 Value;
	};

	const FAsyncToAllCase Cases[] =
	{
		{ ERHIAccess::SRVCompute | ERHIAccess::VertexOrIndexBuffer, ERHIAccess::SRVMask | ERHIAccess::CopySrc, 0x11223344u },
		{ ERHIAccess::SRVMask | ERHIAccess::CopySrc, ERHIAccess::SRVMask | ERHIAccess::CopySrc, 0x22334455u },
		{ ERHIAccess::SRVMask, ERHIAccess::SRVMask, 0x33445566u },
		{ ERHIAccess::VertexOrIndexBuffer, ERHIAccess::SRVGraphics, 0x44556677u },
	};

	bool bPassed = true;

	for (const FAsyncToAllCase& Case : Cases)
	{
		const FRHITransitionInfo ToAsyncUAV[] =
		{
			FRHITransitionInfo(MainBuffer, ERHIAccess::SRVCompute, ERHIAccess::UAVCompute),
			FRHITransitionInfo(SiblingBuffer, ERHIAccess::SRVCompute, ERHIAccess::UAVCompute),
			FRHITransitionInfo(MainTexture, ERHIAccess::SRVCompute, ERHIAccess::UAVCompute),
			FRHITransitionInfo(SiblingTexture, ERHIAccess::SRVCompute, ERHIAccess::UAVCompute),
		};
		RHICmdList.Transition(ToAsyncUAV, ERHIPipeline::Graphics, ERHIPipeline::AsyncCompute);

		{
			FRHICommandListScopedPipeline AsyncScope(RHICmdList, ERHIPipeline::AsyncCompute);
			RHICmdList.ClearUAVUint(MainBufferUAV, FUintVector4(Case.Value));
			RHICmdList.ClearUAVUint(SiblingBufferUAV, FUintVector4(Case.Value));
			RHICmdList.ClearUAVUint(MainTextureUAV, FUintVector4(Case.Value));
			RHICmdList.ClearUAVUint(SiblingTextureUAV, FUintVector4(Case.Value));
		}

		// Batch graphics-readable targets alongside compute-only siblings in one AsyncCompute -> All transition.
		const FRHITransitionInfo ToAllRead[] =
		{
			FRHITransitionInfo(MainBuffer, ERHIAccess::UAVCompute, Case.BufferAccess),
			FRHITransitionInfo(SiblingBuffer, ERHIAccess::UAVCompute, ERHIAccess::SRVCompute),
			FRHITransitionInfo(MainTexture, ERHIAccess::UAVCompute, Case.TextureAccess),
			FRHITransitionInfo(SiblingTexture, ERHIAccess::UAVCompute, ERHIAccess::SRVCompute),
		};
		RHICmdList.Transition(ToAllRead, ERHIPipeline::AsyncCompute, ERHIPipeline::All);
		RHICmdList.SubmitAndBlockUntilGPUIdle();

		const bool bBufferHasCopySrc = EnumHasAnyFlags(Case.BufferAccess, ERHIAccess::CopySrc);
		const bool bTextureHasCopySrc = EnumHasAnyFlags(Case.TextureAccess, ERHIAccess::CopySrc);

		FRHIGPUBufferReadback BufferReadback(TEXT("AsyncToAllBarrierTest_BufferReadback"));
		FRHIGPUTextureReadback TextureReadback(TEXT("AsyncToAllBarrierTest_TextureReadback"));

		if (bBufferHasCopySrc)
		{
			BufferReadback.EnqueueCopy(RHICmdList, MainBuffer, sizeof(uint32));
		}

		if (bTextureHasCopySrc)
		{
			TextureReadback.EnqueueCopy(RHICmdList, MainTexture);
		}

		const FRHITransitionInfo ToGraphics[] =
		{
			FRHITransitionInfo(MainBuffer, Case.BufferAccess, bBufferHasCopySrc ? ERHIAccess::SRVCompute : ERHIAccess::CopySrc),
			FRHITransitionInfo(SiblingBuffer, ERHIAccess::SRVCompute, ERHIAccess::SRVCompute),
			FRHITransitionInfo(MainTexture, Case.TextureAccess, bTextureHasCopySrc ? ERHIAccess::SRVCompute : ERHIAccess::CopySrc),
			FRHITransitionInfo(SiblingTexture, ERHIAccess::SRVCompute, ERHIAccess::SRVCompute),
		};
		RHICmdList.Transition(ToGraphics, ERHIPipeline::All, ERHIPipeline::Graphics);

		if (!bBufferHasCopySrc)
		{
			BufferReadback.EnqueueCopy(RHICmdList, MainBuffer, sizeof(uint32));
			RHICmdList.Transition(FRHITransitionInfo(MainBuffer, ERHIAccess::CopySrc, ERHIAccess::SRVCompute));
		}

		if (!bTextureHasCopySrc)
		{
			TextureReadback.EnqueueCopy(RHICmdList, MainTexture);
			RHICmdList.Transition(FRHITransitionInfo(MainTexture, ERHIAccess::CopySrc, ERHIAccess::SRVCompute));
		}

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		const uint32 BufferValue = *static_cast<const uint32*>(BufferReadback.Lock(sizeof(uint32)));
		BufferReadback.Unlock();

		int32 RowPitchInPixels = 0;
		const uint32 TextureValue = *static_cast<const uint32*>(TextureReadback.Lock(RowPitchInPixels));
		TextureReadback.Unlock();

		if (BufferValue != Case.Value || TextureValue != Case.Value)
		{
			UE_LOGF(LogRHIUnitTestCommandlet, Error, "AsyncToAllBarrierTest: expected 0x%08x, got buffer=0x%08x texture=0x%08x.", Case.Value, BufferValue, TextureValue);
			bPassed = false;
		}
	}

	return bPassed;
}
