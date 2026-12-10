// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"

struct FGpuTlsfCopyOp;


/**
 * Maximum bytes copied by a single shader thread group. The CPU subdivides
 * each FGpuTlsfCopyOp into sub-ops of up to this size before dispatching. Tuning
 * notes:
 *   - Smaller -> more groups, finer-grained parallelism, more sub-op upload.
 *   - Larger  -> fewer groups, longer per-group loops, less GPU occupancy
 *                for small copies.
 * 64 KB is a reasonable default for desktop GPUs.
 */
static constexpr uint32 GPU_TLSF_COPY_CHUNK_SIZE = 64 * 1024;


/**
 * Schedule the GPU copies needed to satisfy a list of FGpuTlsfCopyOps against a
 * single backing buffer, dispatched as a single compute pass.
 *
 * Overlap contract: each op's source and destination ranges must be either
 * (a) disjoint — order-independent, split into GPU_TLSF_COPY_CHUNK_SIZE-bounded
 * sub-ops and copied by parallel thread groups; or (b) overlapping with
 * DstOffset <= SrcOffset — the shape produced by left-compaction defrag, copied
 * as a single serialized, ascending ("forward") sub-op so the overlap region is
 * never raced. An overlapping op with DstOffset > SrcOffset would require a
 * reverse copy, which this pass does not implement, and trips a check.
 *
 * Pool size limit: the backing buffer must be < 4 GiB. The compute shader
 * indexes it as a RWByteAddressBuffer, whose offset parameter is HLSL `uint`
 * (32-bit), and the GPU sub-op offsets are uint32. Allocators configured with
 * larger pools will trip a checkf in FGpuTlsfAllocator::Initialize; copy ops
 * whose endpoints exceed UINT32_MAX will trip a checkf inside this pass. If you
 * need more than 4 GiB of GPU memory, shard it into multiple < 4 GiB pool
 * buffers with one allocator each.
 *
 * The pool buffer must be 4-byte addressable (FRDGBufferRef created with
 * EBufferUsageFlags::ByteAddressBuffer | UnorderedAccess | ShaderResource).
 *
 * Safe to call with an empty Ops list (returns immediately).
 *
 * The caller is responsible for invoking FGpuTlsfAllocator::CommitPendingMoves
 * after this pass executes (or after appropriate GPU fencing if the
 * allocator's state must remain consistent with in-flight GPU work).
 */
RENDERCORE_API void AddGpuTlsfCopyPass(
	FRDGBuilder& GraphBuilder,
	FRDGBufferRef PoolBuffer,
	TArrayView<const FGpuTlsfCopyOp> Ops);


namespace UE::GpuTlsfCopyPass::Internal
{
	/**
	 * GPU-facing sub-op descriptor; must match FCopySubOp in GpuTlsfCopy.usf.
	 * Declared here (rather than only in the .cpp) so unit tests can validate the
	 * overflow-safe sub-op expansion without allocating a multi-GiB GPU buffer.
	 * Not part of the public API — for internal use and testing only.
	 */
	struct FCopySubOp
	{
		uint32 SrcOffset    = 0;
		uint32 DstOffset    = 0;
		uint32 Size         = 0;
		uint32 bForwardCopy = 0;	// Non-zero => overlapping op, run as a serial forward copy.
	};
	static_assert(sizeof(FCopySubOp) == 16, "FCopySubOp must be 16 bytes to match HLSL layout.");

	/**
	 * Split one copy op into GPU-dispatchable sub-ops, enforcing the overlap
	 * contract and the uint32 addressing limit. Disjoint ops fan out into
	 * chunk-bounded parallel sub-ops; an overlapping (DstOffset <= SrcOffset) op
	 * collapses to a single forward sub-op. Exposed for tests; production code
	 * should call AddGpuTlsfCopyPass.
	 */
	void ExpandOpToSubOps(const FGpuTlsfCopyOp& Op, TArray<FCopySubOp>& OutSubOps);
}
