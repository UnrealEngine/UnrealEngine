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

	void Reset()
	{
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

#endif
