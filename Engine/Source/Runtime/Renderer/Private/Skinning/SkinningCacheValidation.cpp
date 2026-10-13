// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheValidation.h"

#include "Skinning/SkinningCacheAlgorithms.h"

#if !UE_BUILD_SHIPPING

#include "LogRenderer.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

void FSkinningCacheStateValidation::Validate(FRDGBuilder& GraphBuilder, TConstArrayView<uint32> ExpectedWords, const TBitArray<>& Tracked, const TRefCountPtr<FRDGPooledBuffer>& StateDataBuffer, uint32 FirstStateWord)
{
	// Earlier readbacks first, each against the words uploaded with it.
	while (!PendingReadbacks.IsEmpty() && PendingReadbacks[0]->Readback.IsReady())
	{
		const FPendingReadback& Pending = *PendingReadbacks[0];
		const uint32 NumWords = uint32(Pending.ExpectedWords.Num());
		const uint32* GPUWords = static_cast<const uint32*>(PendingReadbacks[0]->Readback.Lock((Pending.FirstStateWord + NumWords) * sizeof(uint32))) + Pending.FirstStateWord;

		constexpr int32 MaxLoggedMismatches = 8;
		int32 NumMismatches = 0;

		for (const uint32 StateIndex : UE::SkinningCache::EnumerateSetBits(Pending.Tracked))
		{
			if (StateIndex >= NumWords || GPUWords[StateIndex] == Pending.ExpectedWords[StateIndex])
			{
				continue;
			}

			if (NumMismatches < MaxLoggedMismatches)
			{
				UE_LOGF(LogRenderer, Error, "Skinning instance state %u: GPU 0x%08x, CPU 0x%08x (LOD in the top bits, raster entry below)", StateIndex, GPUWords[StateIndex], Pending.ExpectedWords[StateIndex]);
			}
			++NumMismatches;
		}

		if (NumMismatches > MaxLoggedMismatches)
		{
			UE_LOGF(LogRenderer, Error, "Skinning instance states: %d mismatches in this readback (%d logged)", NumMismatches, MaxLoggedMismatches);
		}

		PendingReadbacks[0]->Readback.Unlock();
		PendingReadbacks.RemoveAt(0);
	}

	if (ExpectedWords.IsEmpty() || !StateDataBuffer || PendingReadbacks.Num() >= MaxPendingReadbacks)
	{
		return;
	}

	TUniquePtr<FPendingReadback> Pending = MakeUnique<FPendingReadback>();
	Pending->ExpectedWords = ExpectedWords;
	Pending->Tracked = Tracked;
	Pending->FirstStateWord = FirstStateWord;
	AddEnqueueCopyPass(GraphBuilder, &Pending->Readback, GraphBuilder.RegisterExternalBuffer(StateDataBuffer), (FirstStateWord + ExpectedWords.Num()) * sizeof(uint32));
	PendingReadbacks.Add(MoveTemp(Pending));
}

#endif
