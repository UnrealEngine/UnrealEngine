// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GpuTlsfCopyPass.h"
#include "GpuTlsfAllocator.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "ShaderCompilerCore.h"
#include "RHIDefinitions.h"


// FCopySubOp (the GPU-facing descriptor that must match FCopySubOp in
// GpuTlsfCopy.usf) lives in the header so the sub-op expansion can be unit tested.
using UE::GpuTlsfCopyPass::Internal::FCopySubOp;


// =============================================================================
// Shader declaration
// =============================================================================

class FGpuTlsfCopyCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FGpuTlsfCopyCS);
	SHADER_USE_PARAMETER_STRUCT(FGpuTlsfCopyCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FCopySubOp>, SubOps)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer,              PoolBuffer)
		SHADER_PARAMETER(uint32, NumSubOps)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
	}
	// The group size lives in the shader (numthreads); nothing to inject from C++.
};

IMPLEMENT_GLOBAL_SHADER(FGpuTlsfCopyCS, "/Engine/Private/GpuTlsfCopy.usf", "GpuTlsfCopyCS", SF_Compute);


// =============================================================================
// Sub-op expansion
// =============================================================================
//
// Disjoint ops may span more bytes than a single thread group should handle, so
// they are split into GPU_TLSF_COPY_CHUNK_SIZE-bounded sub-ops dispatched as one
// group each. Overlapping (left-compacting) ops cannot be chunked across groups —
// the groups would run in an arbitrary order and race on the overlap region — so
// they collapse to a single serialized forward sub-op instead.

void UE::GpuTlsfCopyPass::Internal::ExpandOpToSubOps(
	const FGpuTlsfCopyOp& Op,
	TArray<FCopySubOp>& OutSubOps)
{
	// Overflow-free endpoint guard. Offsets are uint64 but the shader addresses
	// the pool with uint32 offsets, so every one-past-the-end must fit in uint32.
	// (Max - Offset) >= Size is the overflow-free form of (Offset + Size) <= Max —
	// the naive add would wrap when an endpoint sits near 4 GiB.
	const uint64 MaxOffset = TNumericLimits<uint32>::Max();
	checkf(Op.SrcOffset <= MaxOffset &&
		   Op.DstOffset <= MaxOffset &&
		   (MaxOffset - Op.SrcOffset) >= Op.Size &&
		   (MaxOffset - Op.DstOffset) >= Op.Size,
		TEXT("AddGpuTlsfCopyPass: op endpoint exceeds the 4 GiB pool addressing limit ")
		TEXT("(src=%llu, dst=%llu, size=%llu). The compute shader uses uint32 offsets; ")
		TEXT("shard pools >= 4 GiB into multiple < 4 GiB backing buffers, one allocator each."),
		(unsigned long long)Op.SrcOffset,
		(unsigned long long)Op.DstOffset,
		(unsigned long long)Op.Size);

	// The two endpoint sums are proven <= MaxOffset above, so they cannot wrap.
	const bool bOverlap = (Op.DstOffset < Op.SrcOffset + Op.Size) &&
						  (Op.SrcOffset < Op.DstOffset + Op.Size);

	// Left-compaction defrag only ever slides blocks toward lower addresses, so
	// an overlapping op must have DstOffset <= SrcOffset. Such a copy is safe as a
	// forward (ascending) copy. A dst > src overlap would require a reverse copy,
	// which this pass does not implement — reject it rather than corrupt data.
	checkf(!bOverlap || Op.DstOffset <= Op.SrcOffset,
		TEXT("AddGpuTlsfCopyPass: overlapping copy with dst (%llu) > src (%llu), size=%llu. ")
		TEXT("Only forward copies with dst <= src are supported; a dst > src overlap needs a ")
		TEXT("reverse copy. Defrag must emit left-compacting (dst <= src) ops only."),
		(unsigned long long)Op.DstOffset,
		(unsigned long long)Op.SrcOffset,
		(unsigned long long)Op.Size);

	if (bOverlap)
	{
		// One sub-op, one group, serialized ascending copy — see the shader's
		// forward path. Not chunked, because ordering across groups is undefined.
		FCopySubOp Sub;
		Sub.SrcOffset    = (uint32)Op.SrcOffset;
		Sub.DstOffset    = (uint32)Op.DstOffset;
		Sub.Size         = (uint32)Op.Size;
		Sub.bForwardCopy = 1;
		OutSubOps.Add(Sub);
		return;
	}

	uint64 Cursor = 0;
	while (Cursor < Op.Size)
	{
		const uint64 ChunkSize = FMath::Min<uint64>(Op.Size - Cursor, GPU_TLSF_COPY_CHUNK_SIZE);
		FCopySubOp Sub;
		Sub.SrcOffset    = (uint32)(Op.SrcOffset + Cursor);
		Sub.DstOffset    = (uint32)(Op.DstOffset + Cursor);
		Sub.Size         = (uint32)ChunkSize;
		Sub.bForwardCopy = 0;
		OutSubOps.Add(Sub);
		Cursor += ChunkSize;
	}
}


// =============================================================================
// AddGpuTlsfCopyPass — batched compute path, handles arbitrary op sizes
// =============================================================================

void AddGpuTlsfCopyPass(
	FRDGBuilder& GraphBuilder,
	FRDGBufferRef PoolBuffer,
	TArrayView<const FGpuTlsfCopyOp> Ops)
{
	if (Ops.IsEmpty())
	{
		return;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "GpuTlsfCopy(%d ops)", Ops.Num());

	// Expand every op into sub-ops. Disjoint ops fan out into
	// <= GPU_TLSF_COPY_CHUNK_SIZE parallel sub-ops; overlapping ops collapse to a
	// single forward sub-op. Both the 4 GiB addressing limit and the overlap
	// contract are asserted inside ExpandOpToSubOps.
	TArray<FCopySubOp> SubOps;
	SubOps.Reserve(Ops.Num() * 2);

	for (const FGpuTlsfCopyOp& Op : Ops)
	{
		if (Op.Size == 0)
		{
			continue;
		}
		UE::GpuTlsfCopyPass::Internal::ExpandOpToSubOps(Op, SubOps);
	}

	if (SubOps.IsEmpty())
	{
		return;
	}

	FRDGBufferRef SubOpsBuffer = CreateStructuredBuffer(
		GraphBuilder,
		TEXT("GpuTlsfCopy.SubOps"),
		sizeof(FCopySubOp),
		SubOps.Num(),
		SubOps.GetData(),
		SubOps.Num() * sizeof(FCopySubOp));

	TShaderMapRef<FGpuTlsfCopyCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FGpuTlsfCopyCS::FParameters* Params = GraphBuilder.AllocParameters<FGpuTlsfCopyCS::FParameters>();
	Params->SubOps     = GraphBuilder.CreateSRV(SubOpsBuffer);
	Params->PoolBuffer = GraphBuilder.CreateUAV(PoolBuffer);
	Params->NumSubOps  = (uint32)SubOps.Num();

	// One group per sub-op. A large disjoint op can exceed the 65535 per-dimension
	// group limit, so wrap the count into 2D/3D; the shader unwraps via
	// GetUnWrappedDispatchGroupId and early-outs on the over-allocated tail.
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("GpuTlsfCopyCS(%d chunks)", SubOps.Num()),
		ComputeShader,
		Params,
		FComputeShaderUtils::GetGroupCountWrapped(SubOps.Num()));
}
