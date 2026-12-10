// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "RHIGPUReadback.h"

#if !UE_BUILD_SHIPPING

/**
 * r.Skinning.InstanceLOD.Validate: reads back the instance states and logs every tracked state whose GPU scene instance holds another
 * state word or state index than the CPU uploaded.
 */
class FSkinningCacheStateValidation
{
public:
	/** The uploaded states: each state's word and the GPU scene instance id that holds it (NoInstanceId for none). */
	struct FExpectedStates
	{
		TConstArrayView<uint32> Words;
		TConstArrayView<uint32> InstanceIds;
	};

	/** Compares the readbacks that are ready, then queues a readback of the instance states of the tracked states. */
	void Validate(FRDGBuilder& GraphBuilder, const FExpectedStates& Expected, const TBitArray<>& Tracked, const TRefCountPtr<FRDGPooledBuffer>& InstanceStateBuffer);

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
		TArray<uint32> InstanceIds;
		TBitArray<> Tracked;
		uint32 NumInstanceIds = 0;
	};

	static constexpr int32 MaxPendingReadbacks = 4;
	TArray<TUniquePtr<FPendingReadback>> PendingReadbacks;
};

/**
 * r.Skinning.Cache.ValidateHistory: reads back the first vertices of both poses of a few raster entries after the skin pass and checks
 * the alternating history bit for bit: a skin leaves the last pose of the previous frame (or, for a new pose in a later plan of the frame,
 * the pose skinned earlier in the frame) as the previous one, a hold leaves both poses equal. Entries are checked only across consecutive
 * plans that both read them back.
 */
class FSkinningCacheHistoryValidation
{
public:
	/** A raster entry written this frame: its slot write's flags, the size of one pose, and a vertex range the skin pass writes. */
	struct FSample
	{
		uint32 EntryOffset = 0;
		uint32 FirstVertex = 0;
		uint32 NumVertices = 0;
		uint32 NumPoseBytes = 0;
		uint32 SlotWriteFlags = 0;
	};

	static constexpr int32 MaxSamplesPerFrame = 8;

	/**
	 * Checks the readbacks that are ready, then queues a readback of the samples from Storage (after this plan's skin pass).
	 * Several plans may share a FrameNumber. A written entry keeps the previous frame's last pose as its previous pose, unless a later plan
	 * of the frame skins a new pose into the other half: then the pose skinned earlier in the frame becomes the previous one.
	 */
	void Validate(FRDGBuilder& GraphBuilder, FRDGBufferRef Storage, TConstArrayView<FSample> Samples, uint32 FrameNumber);

	void InvalidateHistory()
	{
		if (!PendingReadbacks.IsEmpty())
		{
			PendingReadbacks.Last()->bHasHistoryBreakAfter = true;
		}
		else
		{
			LastCurrentPoses.Reset();
		}
	}

	void Reset(FRHICommandListBase& RHICmdList)
	{
		// Copies into pending readbacks can still be queued on the RHI thread: release the readbacks after them.
		if (!PendingReadbacks.IsEmpty())
		{
			RHICmdList.EnqueueLambda(TEXT("ReleaseSkinningCacheValidationReadbacks"), [Readbacks = MoveTemp(PendingReadbacks)](FRHICommandListBase&) {});
		}

		PendingReadbacks.Reset();
		LastCurrentPoses.Reset();
		LastCheckedFrame = MAX_uint32;
	}

private:
	struct FPendingReadback
	{
		FRHIGPUBufferReadback Readback{ TEXT("Skinning.HistoryValidation") };
		TArray<FSample> Samples;
		uint32 Frame = 0;
		bool bHasHistoryBreakAfter = false;
	};

	/**
	 * The current pose of an entry read back in the last checked plan, and the pose its previous half must hold:
	 * the last frame's current pose in the first plan of a frame, unchanged in later plans of the frame that don't flip.
	 */
	struct FLastCurrentPose
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> PreviousPositions;
		uint32 EntryOffset = 0;
		uint32 CurrentPoseHalf = 0;
	};

	void Check(const FPendingReadback& Pending, const uint8* Data);

	static constexpr int32 MaxPendingReadbacks = 4;
	TArray<TUniquePtr<FPendingReadback>> PendingReadbacks;
	TArray<FLastCurrentPose> LastCurrentPoses;
	uint32 LastCheckedFrame = MAX_uint32;
};

#endif
