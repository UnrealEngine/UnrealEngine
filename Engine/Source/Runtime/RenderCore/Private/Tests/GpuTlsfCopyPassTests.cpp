// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GpuTlsfCopyPass.h"
#include "GpuTlsfAllocator.h"

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	constexpr uint32 GpuTlsfTest_PoolSize = 16u << 20;	// 16 MiB pool — large enough to host a multi-MB op.

	void FillPattern(TArray<uint8>& OutBytes, uint32 NumBytes, uint32 Seed)
	{
		OutBytes.SetNumUninitialized(NumBytes);
		for (uint32 i = 0; i < NumBytes; ++i)
		{
			OutBytes[i] = (uint8)((i ^ (i >> 8) ^ Seed) & 0xFFu);
		}
	}

	// Latent command: poll a readback until ready, then run a verification
	// callback against the bytes. The verify callback runs on the game thread
	// and can call TestEqual / AddError on the captured test instance.
	class FGpuTlsfWaitForReadback : public IAutomationLatentCommand
	{
	public:
		using FVerifyFn = TFunction<void(const uint8* /*Data*/, uint32 /*NumBytes*/)>;

		FGpuTlsfWaitForReadback(
			TSharedRef<FRHIGPUBufferReadback> InReadback,
			uint32 InNumBytes,
			FVerifyFn InVerifyFn,
			double InTimeoutSeconds = 10.0)
			: Readback(MoveTemp(InReadback))
			, NumBytes(InNumBytes)
			, VerifyFn(MoveTemp(InVerifyFn))
			, Deadline(FPlatformTime::Seconds() + InTimeoutSeconds)
		{
		}

		virtual bool Update() override
		{
			if (!Readback->IsReady())
			{
				if (FPlatformTime::Seconds() > Deadline)
				{
					// Give up. Calling the verify callback with nullptr lets
					// it record a failure with context rather than silently
					// returning.
					VerifyFn(nullptr, 0);
					return true;
				}
				return false;
			}

			// FRHIGPUBufferReadback::Lock asserts it runs on the rendering
			// thread, so copy the bytes out via a render-thread command and
			// block until it finishes. The verify callback then runs on the
			// game thread, where TestEqual / AddError are safe to call.
			TArray<uint8> Bytes;
			Bytes.SetNumUninitialized(NumBytes);
			FRHIGPUBufferReadback* ReadbackPtr = &Readback.Get();
			uint8* BytesData = Bytes.GetData();
			const uint32 LocalNumBytes = NumBytes;

			ENQUEUE_RENDER_COMMAND(GpuTlsfReadbackCopy)(
				[ReadbackPtr, BytesData, LocalNumBytes](FRHICommandListImmediate&)
				{
					const void* Src = ReadbackPtr->Lock(LocalNumBytes);
					FMemory::Memcpy(BytesData, Src, LocalNumBytes);
					ReadbackPtr->Unlock();
				});
			FlushRenderingCommands();

			VerifyFn(Bytes.GetData(), NumBytes);
			return true;
		}

	private:
		TSharedRef<FRHIGPUBufferReadback> Readback;
		uint32      NumBytes;
		FVerifyFn   VerifyFn;
		double      Deadline;
	};

	// Builds a graph that: creates a byte-address pool buffer, uploads
	// SourceBytes into it, runs AddGpuTlsfCopyPass, then queues a full
	// readback into the supplied FRHIGPUBufferReadback.
	void ScheduleGpuTlsfCopyAndReadback(
		const TArray<uint8>& SourceBytes,
		const TArray<FGpuTlsfCopyOp>& CopyOps,
		TSharedRef<FRHIGPUBufferReadback> Readback)
	{
		ENQUEUE_RENDER_COMMAND(GpuTlsfCopyPassTest)(
			[SourceBytes, CopyOps, Readback](FRHICommandListImmediate& RHICmdList)
			{
				FRDGBuilder GraphBuilder(RHICmdList);

				const FRDGBufferDesc Desc = FRDGBufferDesc::CreateByteAddressDesc(GpuTlsfTest_PoolSize);
				FRDGBufferRef PoolBuffer = GraphBuilder.CreateBuffer(Desc, TEXT("GpuTlsfTest.PoolBuffer"));

				GraphBuilder.QueueBufferUpload(
					PoolBuffer,
					SourceBytes.GetData(),
					GpuTlsfTest_PoolSize,
					ERDGInitialDataFlags::None);

				AddGpuTlsfCopyPass(GraphBuilder, PoolBuffer, CopyOps);

				AddEnqueueCopyPass(GraphBuilder, &Readback.Get(), PoolBuffer, GpuTlsfTest_PoolSize);

				GraphBuilder.Execute();
			});
	}

	// Compute the byte image the GPU buffer should contain after applying CopyOps,
	// as CPU-side ground truth to memcmp against.
	//
	// Memmove (not Memcpy) matches a single op's internal dst <= src overlap, where
	// the GPU does an ascending forward copy.
	//
	// The GPU runs all sub-ops concurrently with no inter-op ordering (every group
	// reads the once-uploaded buffer), so this sequential model only agrees when the
	// ops are mutually independent — no op's source or dest intersects another op's
	// dest. The test data guarantees that; don't add cross-dependent ops.
	TArray<uint8> ComputeExpectedBytes(const TArray<uint8>& SourceBytes, const TArray<FGpuTlsfCopyOp>& Ops)
	{
		TArray<uint8> Expected = SourceBytes;
		for (const FGpuTlsfCopyOp& Op : Ops)
		{
			FMemory::Memmove(
				Expected.GetData() + Op.DstOffset,
				Expected.GetData() + Op.SrcOffset,
				Op.Size);
		}
		return Expected;
	}
}


// =============================================================================
// Test: GpuTlsfAllocator.CopyPass.Compute
//
// Round-trips a deterministic byte pattern through AddGpuTlsfCopyPass. Four
// non-overlapping ops cover every sub-op chunking regime:
//   - 32 KiB  (one sub-op, below chunk size)
//   - 64 KiB  (one sub-op, exactly chunk size)
//   - 128 KiB (two sub-ops, forces split)
//   - 5  MiB  (80 sub-ops, the large-copy regime)
// Verifies the destination ranges receive the expected source bytes and
// untouched ranges are unchanged.
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGpuTlsfCopyPass_Compute, "GpuTlsfAllocator.CopyPass.Compute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FGpuTlsfCopyPass_Compute::RunTest(const FString&)
{
	TArray<uint8> SourceBytes;
	FillPattern(SourceBytes, GpuTlsfTest_PoolSize, /*Seed=*/0x37u);

	// Four non-overlapping ops covering every interesting sub-op chunking
	// regime. Sources sit in the first ~6 MiB, destinations in the second
	// ~10 MiB — chosen so no destination overlaps any source, exercising the
	// disjoint (fully parallel) branch of the contract. The overlapping branch is
	// covered by GpuTlsfAllocator.CopyPass.Overlapping.
	TArray<FGpuTlsfCopyOp> Ops;
	auto AddOp = [&Ops](uint64 Src, uint64 Dst, uint64 Size)
	{
		FGpuTlsfCopyOp Op;
		Op.SrcOffset = Src;
		Op.DstOffset = Dst;
		Op.Size      = Size;
		Ops.Add(Op);
	};
	AddOp(/*src=*/0,                     /*dst=*/ 6u * 1024u * 1024u,        /*size=*/   32u * 1024u);	// 1 sub-op, < chunk size
	AddOp(/*src=*/  64u * 1024u,         /*dst=*/ 7u * 1024u * 1024u,        /*size=*/   64u * 1024u);	// 1 sub-op, == chunk size
	AddOp(/*src=*/ 192u * 1024u,         /*dst=*/ 8u * 1024u * 1024u,        /*size=*/  128u * 1024u);	// 2 sub-ops, forces split
	AddOp(/*src=*/ 512u * 1024u,         /*dst=*/10u * 1024u * 1024u,        /*size=*/ 5120u * 1024u);	// ~5 MiB, 80 sub-ops

	TArray<uint8> Expected = ComputeExpectedBytes(SourceBytes, Ops);

	TSharedRef<FRHIGPUBufferReadback> Readback = MakeShared<FRHIGPUBufferReadback>(TEXT("GpuTlsfTest.Readback.Compute"));
	ScheduleGpuTlsfCopyAndReadback(SourceBytes, Ops, Readback);

	ADD_LATENT_AUTOMATION_COMMAND(FGpuTlsfWaitForReadback(
		Readback,
		GpuTlsfTest_PoolSize,
		[this, Expected = MoveTemp(Expected)](const uint8* GpuBytes, uint32 NumBytes)
		{
			if (GpuBytes == nullptr)
			{
				AddError(TEXT("Compute path: readback did not complete within timeout."));
				return;
			}
			if (!TestEqual(TEXT("Compute path: readback byte count"), NumBytes, GpuTlsfTest_PoolSize))
			{
				return;
			}

			const int32 Cmp = FMemory::Memcmp(GpuBytes, Expected.GetData(), NumBytes);
			TestEqual(TEXT("Compute path: GPU buffer matches expected post-copy state"), Cmp, 0);

			if (Cmp != 0)
			{
				// Locate the first divergent byte so the failure is actionable.
				for (uint32 i = 0; i < NumBytes; ++i)
				{
					if (GpuBytes[i] != Expected[i])
					{
						AddError(FString::Printf(
							TEXT("Compute path: first mismatch at byte offset %u (got 0x%02X, expected 0x%02X)."),
							i, GpuBytes[i], Expected[i]));
						break;
					}
				}
			}
		}));

	return true;
}


// =============================================================================
// Test: GpuTlsfAllocator.CopyPass.Overlapping
//
// Exercises the forward (ascending) copy path for overlapping ops with
// dst < src, the shape left-compaction defrag produces. Two ops:
//   - src=64 KiB, dst=0, size=128 KiB   -> [0,128KiB) overlaps [64KiB,192KiB),
//     large displacement, size > chunk size (must stay a single serial sub-op).
//   - src=200 KiB, dst=192 KiB, size=32 KiB -> small 8 KiB displacement overlap.
// The two ops touch disjoint regions of the buffer, so cross-op ordering does not
// matter. Ground truth comes from Memmove, which matches the GPU's forward copy
// for dst <= src overlaps.
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGpuTlsfCopyPass_Overlapping, "GpuTlsfAllocator.CopyPass.Overlapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FGpuTlsfCopyPass_Overlapping::RunTest(const FString&)
{
	TArray<uint8> SourceBytes;
	FillPattern(SourceBytes, GpuTlsfTest_PoolSize, /*Seed=*/0x9Eu);

	TArray<FGpuTlsfCopyOp> Ops;
	auto AddOp = [&Ops](uint64 Src, uint64 Dst, uint64 Size)
	{
		FGpuTlsfCopyOp Op;
		Op.SrcOffset = Src;
		Op.DstOffset = Dst;
		Op.Size      = Size;
		Ops.Add(Op);
	};
	AddOp(/*src=*/  64u * 1024u, /*dst=*/           0u, /*size=*/ 128u * 1024u);	// large-displacement overlap
	AddOp(/*src=*/ 200u * 1024u, /*dst=*/ 192u * 1024u, /*size=*/  32u * 1024u);	// small-displacement overlap

	TArray<uint8> Expected = ComputeExpectedBytes(SourceBytes, Ops);

	TSharedRef<FRHIGPUBufferReadback> Readback = MakeShared<FRHIGPUBufferReadback>(TEXT("GpuTlsfTest.Readback.Overlapping"));
	ScheduleGpuTlsfCopyAndReadback(SourceBytes, Ops, Readback);

	ADD_LATENT_AUTOMATION_COMMAND(FGpuTlsfWaitForReadback(
		Readback,
		GpuTlsfTest_PoolSize,
		[this, Expected = MoveTemp(Expected)](const uint8* GpuBytes, uint32 NumBytes)
		{
			if (GpuBytes == nullptr)
			{
				AddError(TEXT("Overlapping path: readback did not complete within timeout."));
				return;
			}
			if (!TestEqual(TEXT("Overlapping path: readback byte count"), NumBytes, GpuTlsfTest_PoolSize))
			{
				return;
			}

			const int32 Cmp = FMemory::Memcmp(GpuBytes, Expected.GetData(), NumBytes);
			TestEqual(TEXT("Overlapping path: GPU buffer matches expected forward-copy state"), Cmp, 0);

			if (Cmp != 0)
			{
				for (uint32 i = 0; i < NumBytes; ++i)
				{
					if (GpuBytes[i] != Expected[i])
					{
						AddError(FString::Printf(
							TEXT("Overlapping path: first mismatch at byte offset %u (got 0x%02X, expected 0x%02X)."),
							i, GpuBytes[i], Expected[i]));
						break;
					}
				}
			}
		}));

	return true;
}


// =============================================================================
// Test: GpuTlsfAllocator.CopyPass.ExpandSubOps
//
// CPU-only coverage of ExpandOpToSubOps for the uint32 overflow / overlap logic
// that we cannot exercise on a real buffer (a ~4 GiB pool is not allocatable in a
// unit test). Deliberately stays at/just below UINT32_MAX so it never trips the
// checkf guard (which would crash the runner).
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGpuTlsfCopyPass_ExpandSubOps, "GpuTlsfAllocator.CopyPass.ExpandSubOps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGpuTlsfCopyPass_ExpandSubOps::RunTest(const FString&)
{
	using UE::GpuTlsfCopyPass::Internal::FCopySubOp;
	using UE::GpuTlsfCopyPass::Internal::ExpandOpToSubOps;

	const uint64 MaxOffset = TNumericLimits<uint32>::Max();	// 0xFFFFFFFF

	// Case 1: disjoint op whose src range ends exactly at UINT32_MAX. Verifies the
	// chunked expansion produces contiguous, non-overflowing uint32 sub-ops that
	// reconstruct the full range.
	{
		const uint64 Size = 256u * 1024u;
		FGpuTlsfCopyOp Op;
		Op.SrcOffset = MaxOffset - Size;	// src ends at MaxOffset; dst far below => disjoint
		Op.DstOffset = 0;
		Op.Size      = Size;

		TArray<FCopySubOp> SubOps;
		ExpandOpToSubOps(Op, SubOps);

		const int32 ExpectedCount = (int32)((Size + GPU_TLSF_COPY_CHUNK_SIZE - 1) / GPU_TLSF_COPY_CHUNK_SIZE);
		TestEqual(TEXT("Disjoint near-4GiB: sub-op count"), SubOps.Num(), ExpectedCount);

		uint64 Reconstructed = 0;
		bool bContiguous = true;
		bool bWithinUint32 = true;
		bool bNoneForward = true;
		for (const FCopySubOp& Sub : SubOps)
		{
			if ((uint64)Sub.SrcOffset != Op.SrcOffset + Reconstructed ||
				(uint64)Sub.DstOffset != Op.DstOffset + Reconstructed)
			{
				bContiguous = false;
			}
			// One-past-the-end of each sub-op must still fit in uint32 (no wrap).
			if ((uint64)Sub.SrcOffset + (uint64)Sub.Size > MaxOffset ||
				(uint64)Sub.DstOffset + (uint64)Sub.Size > MaxOffset)
			{
				bWithinUint32 = false;
			}
			if (Sub.bForwardCopy != 0)
			{
				bNoneForward = false;
			}
			Reconstructed += Sub.Size;
		}

		TestTrue(TEXT("Disjoint near-4GiB: sub-ops are contiguous and correctly offset"), bContiguous);
		TestTrue(TEXT("Disjoint near-4GiB: every sub-op endpoint fits in uint32"), bWithinUint32);
		TestTrue(TEXT("Disjoint near-4GiB: no sub-op flagged as forward"), bNoneForward);
		TestEqual(TEXT("Disjoint near-4GiB: reconstructed size equals op size"), Reconstructed, Size);
	}

	// Case 2: overlapping op (dst < src) must collapse to exactly one forward
	// sub-op regardless of size — chunking it would race across thread groups.
	{
		FGpuTlsfCopyOp Op;
		Op.SrcOffset = 64u * 1024u;
		Op.DstOffset = 0;
		Op.Size      = 256u * 1024u;	// > chunk size, yet must remain a single sub-op

		TArray<FCopySubOp> SubOps;
		ExpandOpToSubOps(Op, SubOps);

		TestEqual(TEXT("Overlap: collapses to a single sub-op"), SubOps.Num(), 1);
		if (SubOps.Num() == 1)
		{
			TestEqual(TEXT("Overlap: sub-op src offset"), (uint64)SubOps[0].SrcOffset, Op.SrcOffset);
			TestEqual(TEXT("Overlap: sub-op dst offset"), (uint64)SubOps[0].DstOffset, Op.DstOffset);
			TestEqual(TEXT("Overlap: sub-op size"), (uint64)SubOps[0].Size, Op.Size);
			TestTrue(TEXT("Overlap: sub-op flagged as forward"), SubOps[0].bForwardCopy != 0);
		}
	}

	return true;
}


#endif	// WITH_DEV_AUTOMATION_TESTS
