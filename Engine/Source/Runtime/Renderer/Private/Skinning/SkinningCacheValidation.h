// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "RHIGPUReadback.h"

#if !UE_BUILD_SHIPPING

/** r.Skinning.InstanceLOD.Validate: reads back the instance state words and logs every word that differs from the words the CPU uploaded. */
class FSkinningCacheStateValidation
{
public:
	/** Compares the readbacks that are ready, then queues one of the state words (from FirstStateWord in StateDataBuffer) against ExpectedWords where bTracked. */
	void Validate(FRDGBuilder& GraphBuilder, TConstArrayView<uint32> ExpectedWords, const TBitArray<>& Tracked, const TRefCountPtr<FRDGPooledBuffer>& StateDataBuffer, uint32 FirstStateWord);

	void Reset(FRHICommandListBase& RHICmdList)
	{
		// Copies into pending readbacks can still be queued on the RHI thread: release the readbacks after them.
		if (!PendingReadbacks.IsEmpty())
		{
			RHICmdList.EnqueueLambda(TEXT("ReleaseSkinningCacheValidationReadbacks"), [Readbacks = MoveTemp(PendingReadbacks)](FRHICommandListBase&) {});
		}

		PendingReadbacks.Reset();
	}

private:
	struct FPendingReadback
	{
		FRHIGPUBufferReadback Readback{ TEXT("Skinning.InstanceStatesValidation") };
		TArray<uint32> ExpectedWords;
		TBitArray<> Tracked;
		uint32 FirstStateWord = 0;
	};

	static constexpr int32 MaxPendingReadbacks = 4;
	TArray<TUniquePtr<FPendingReadback>> PendingReadbacks;
};

/**
 * r.Skinning.Cache.ValidateHistory: reads back the first vertices of both poses of a few raster entries after the skin pass and checks
 * the alternating history bit for bit: a skin leaves the previous frame's current pose as the previous one, a hold leaves both poses equal.
 */
class FSkinningCacheHistoryValidation
{
public:
	/** A raster entry written this frame: its slot write's flags and the size of one pose. */
	struct FSample
	{
		uint32 EntryOffset = 0;
		uint32 NumVertices = 0;
		uint32 NumPoseBytes = 0;
		uint32 SlotWriteFlags = 0;
	};

	static constexpr int32 MaxSamplesPerFrame = 8;

	/** Checks the readbacks that are ready, then queues a readback of the samples from Storage (after this frame's skin pass). */
	void Validate(FRDGBuilder& GraphBuilder, FRDGBufferRef Storage, TConstArrayView<FSample> Samples);

	void Reset(FRHICommandListBase& RHICmdList)
	{
		// Copies into pending readbacks can still be queued on the RHI thread: release the readbacks after them.
		if (!PendingReadbacks.IsEmpty())
		{
			RHICmdList.EnqueueLambda(TEXT("ReleaseSkinningCacheValidationReadbacks"), [Readbacks = MoveTemp(PendingReadbacks)](FRHICommandListBase&) {});
		}

		PendingReadbacks.Reset();
		LastCurrentPoses.Reset();
	}

private:
	struct FPendingReadback
	{
		FRHIGPUBufferReadback Readback{ TEXT("Skinning.HistoryValidation") };
		TArray<FSample> Samples;
		uint64 Frame = 0;
	};

	/** The current pose positions of an entry as read back for Frame. */
	struct FLastCurrentPose
	{
		TArray<FVector3f> Positions;
		uint64 Frame = 0;
		uint32 EntryOffset = 0;
	};

	void Check(const FPendingReadback& Pending, const uint8* Data);

	static constexpr int32 MaxPendingReadbacks = 4;
	TArray<TUniquePtr<FPendingReadback>> PendingReadbacks;
	TArray<FLastCurrentPose> LastCurrentPoses;
	uint64 NumFrames = 0;
};

#endif
