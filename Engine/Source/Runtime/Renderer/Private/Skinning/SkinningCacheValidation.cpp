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

namespace UE::SkinningCache::HistoryValidation
{
	constexpr uint32 MaxVerticesPerSample = 16;
	constexpr uint32 HalfRegionBytes = MaxVerticesPerSample * SKINNING_CACHE_NUM_POSITION_BYTES;
	constexpr uint32 SampleBytes = 2 * HalfRegionBytes;

	uint32 GetNumVertices(const FSkinningCacheHistoryValidation::FSample& Sample)
	{
		return FMath::Min(MaxVerticesPerSample, Sample.NumVertices);
	}

	void LoadPositions(const uint8* HalfData, uint32 NumVertices, TArray<FVector3f>& OutPositions)
	{
		OutPositions.SetNumUninitialized(NumVertices);

		for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			FMemory::Memcpy(&OutPositions[VertexIndex], HalfData + VertexIndex * SKINNING_CACHE_NUM_POSITION_BYTES, sizeof(FVector3f));
		}
	}

	bool ArePositionsEqual(const TArray<FVector3f>& A, const TArray<FVector3f>& B)
	{
		return A.Num() == B.Num() && FMemory::Memcmp(A.GetData(), B.GetData(), A.Num() * sizeof(FVector3f)) == 0;
	}
}

void FSkinningCacheHistoryValidation::Validate(FRDGBuilder& GraphBuilder, FRDGBufferRef Storage, TConstArrayView<FSample> Samples)
{
	using namespace UE::SkinningCache::HistoryValidation;

	while (!PendingReadbacks.IsEmpty() && PendingReadbacks[0]->Readback.IsReady())
	{
		FPendingReadback& Pending = *PendingReadbacks[0];
		const uint8* Data = static_cast<const uint8*>(Pending.Readback.Lock(Pending.Samples.Num() * SampleBytes));
		Check(Pending, Data);
		Pending.Readback.Unlock();
		PendingReadbacks.RemoveAt(0);
	}

	const uint64 Frame = NumFrames;
	++NumFrames;

	if (Samples.IsEmpty() || !Storage || PendingReadbacks.Num() >= MaxPendingReadbacks)
	{
		return;
	}

	const int32 NumSamples = FMath::Min(Samples.Num(), MaxSamplesPerFrame);
	FRDGBufferRef Staging = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(NumSamples * SampleBytes), TEXT("Skinning.HistoryValidationStaging"));

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		const FSample& Sample = Samples[SampleIndex];
		const uint32 NumVertexBytes = GetNumVertices(Sample) * SKINNING_CACHE_NUM_POSITION_BYTES;

		for (uint32 Half = 0; Half < 2; ++Half)
		{
			AddCopyBufferPass(GraphBuilder, Staging, SampleIndex * SampleBytes + Half * HalfRegionBytes, Storage, Sample.EntryOffset + Half * Sample.NumPoseBytes, NumVertexBytes);
		}
	}

	TUniquePtr<FPendingReadback> Pending = MakeUnique<FPendingReadback>();
	Pending->Samples = Samples.Left(NumSamples);
	Pending->Frame = Frame;
	AddEnqueueCopyPass(GraphBuilder, &Pending->Readback, Staging, NumSamples * SampleBytes);
	PendingReadbacks.Add(MoveTemp(Pending));
}

void FSkinningCacheHistoryValidation::Check(const FPendingReadback& Pending, const uint8* Data)
{
	using namespace UE::SkinningCache::HistoryValidation;

	TArray<FVector3f> CurrentPositions;
	TArray<FVector3f> OtherPositions;

	for (int32 SampleIndex = 0; SampleIndex < Pending.Samples.Num(); ++SampleIndex)
	{
		const FSample& Sample = Pending.Samples[SampleIndex];
		const uint32 NumVertices = GetNumVertices(Sample);
		const uint32 CurrentPoseHalf = (Sample.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF) != 0 ? 1u : 0u;
		const uint8* SampleData = Data + SampleIndex * SampleBytes;

		LoadPositions(SampleData + CurrentPoseHalf * HalfRegionBytes, NumVertices, CurrentPositions);
		LoadPositions(SampleData + (1 - CurrentPoseHalf) * HalfRegionBytes, NumVertices, OtherPositions);

		FLastCurrentPose* Last = LastCurrentPoses.FindByPredicate([&Sample](const FLastCurrentPose& Pose)
		{
			return Pose.EntryOffset == Sample.EntryOffset;
		});

		const bool bHasLastFrame = Last && Last->Frame + 1 == Pending.Frame;

		if ((Sample.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_HOLD) != 0)
		{
			if (!ArePositionsEqual(CurrentPositions, OtherPositions))
			{
				UE_LOGF(LogRenderer, Error, "Skinning cache history: held entry at %u has motion (the previous pose differs from the current one).", Sample.EntryOffset);
			}
		}
		else if ((Sample.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS) == 0 && bHasLastFrame)
		{
			if (!ArePositionsEqual(OtherPositions, Last->Positions))
			{
				UE_LOGF(LogRenderer, Error, "Skinning cache history: entry at %u (current half %u) does not keep the last frame's pose as the previous one.", Sample.EntryOffset, CurrentPoseHalf);
			}
		}

		if (!Last)
		{
			Last = &LastCurrentPoses.AddDefaulted_GetRef();
			Last->EntryOffset = Sample.EntryOffset;
		}

		Last->Positions = CurrentPositions;
		Last->Frame = Pending.Frame;
	}

	LastCurrentPoses.RemoveAllSwap([&Pending](const FLastCurrentPose& Pose)
	{
		return Pose.Frame + 1 < Pending.Frame;
	});
}

#endif
