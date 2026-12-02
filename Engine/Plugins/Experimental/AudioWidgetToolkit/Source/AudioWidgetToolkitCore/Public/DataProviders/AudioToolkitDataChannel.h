// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/TripleBuffer.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "DSP/MultithreadedPatching.h"
#include "HAL/UnrealMemory.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Templates/SharedPointer.h"

namespace UE::Audio::WidgetToolkit
{
	// Opts the product into the default (triple-buffered copy) TAudioDataChannel.
	// Specialize next to each such product; view products specialize TAudioDataChannel itself instead.
	template <typename DataType>
	struct TAudioDataChannelUsesDefault
	{
		static_assert(!sizeof(DataType), "No TAudioDataChannel form declared for this data type: specialize TAudioDataChannelUsesDefault next to the type, or specialize TAudioDataChannel for non-owning view products.");
	};

	// A float carries everything it needs, so a copy is safe.
	template <>
	struct TAudioDataChannelUsesDefault<float>
	{
	};

	/**
	 * Latest-wins handover of one data product across a thread boundary; the inbox held by every TAudioThreadSafeDataReceiver.
	 *
	 * SPSC: at most one provider may call StoreData and exactly one thread may call ReadLatestData.
	 * A specialization must be visible everywhere the channel is instantiated for its type, or the ODR is violated:
	 * plugin-owned types specialize in this header; external types define theirs in the header that defines the type.
	 */
	template <typename DataType>
	class TAudioDataChannel
	{
		// Instantiating the default channel requires the product's opt-in, so a view product whose channel
		// specialization is missing or not visible fails here instead of being copied by value.
		static_assert(sizeof(TAudioDataChannelUsesDefault<DataType>) > 0, "See TAudioDataChannelUsesDefault.");

	public:
		// Provider thread only. Discards any unconsumed product.
		void StoreData(const DataType& InData)
		{
			Buffer.GetWriteBuffer() = InData;
			Buffer.SwapWriteBuffers();
		}

		// Receiver thread only. A one-shot read: false when nothing new was stored.
		bool ReadLatestData(DataType& OutData)
		{
			// A fresh TTripleBuffer is not dirty, so this reports nothing until the first StoreData.
			if (!Buffer.IsDirty())
			{
				return false;
			}

			OutData = Buffer.SwapAndRead();

			return true;
		}

	private:
		TTripleBuffer<DataType> Buffer;
	};

	/**
	 * Sample-window inbox, over a lock-free SPSC stream ring.
	 *
	 * Specialized because the view is non-owning: a value copy would leave the receiver pointing at provider memory.
	 * The provider pushes only newly captured samples; ReadLatestData assembles them into a rolling window inside ConsumerBuffer.
	 *
	 * Every member is owned by exactly one side. SetWindow rebuilds the ring on the provider thread only when the
	 * geometry outgrows it and hands it over through PendingRing; the receiver adopts it at its next read, on its own
	 * thread, so nothing the reader touches ever moves under it. Samples still in an abandoned ring are abandoned with
	 * it. A pure geometry change travels the same handover but keeps the ring, so pending stream data survives.
	 */
	template <>
	class TAudioDataChannel<FAudioToolkitFixedSampledSequenceView>
	{
	public:
		// Allocates once for the largest window this inbox will ever need, so later sizing is a no-op.
		// Call from a non-realtime thread before the provider starts.
		// On a locked inbox this is a no-op; later SetWindow calls still re-stamp geometry within the reservation.
		void ReserveAndLockMaxCapacitySamples(const int32 InMaxCapacitySamples, const uint32 InNumDimensions, const uint32 InSampleRate)
		{
			if (bResizeLocked)
			{
				return;
			}

			const bool bSuccess = SetWindow(InMaxCapacitySamples, 0, InNumDimensions, InSampleRate);

			if (bSuccess)
			{
				bResizeLocked = true;
			}
		}

		// Reopens a locked reservation so the ring can be rebuilt for a new capacity or format.
		// Call from a non-realtime thread while the provider is stopped; the next ReserveAndLockMaxCapacitySamples locks again.
		void UnlockResizeCapacity()
		{
			bResizeLocked = false;
		}

		// Publishes the window geometry for the receiver to adopt at its next read. Rebuilds the ring only when the
		// total outgrows the allocated capacity or the format changes; a locked inbox rejects rebuilds but accepts
		// geometry changes within its reservation, keeping pending stream data intact. No-op when nothing changed.
		// Counts must be whole numbers of frames; the reader stays channel-aligned only by that induction.
		bool SetWindow(const int32 InWindowSamples, const int32 InEndOffsetSamples, const uint32 InNumDimensions, const uint32 InSampleRate)
		{
			return PublishGeometry(InWindowSamples, InEndOffsetSamples, InNumDimensions, InSampleRate);
		}

		// Provider thread only. Reader resets on next read.
		void ClearStream()
		{
			if (!Input.IsValid())
			{
				return;
			}

			++RequestedStreamGeneration;

			PublishRing(CurrentOutput);
		}

		// Provider thread only. Pushes newly captured samples; whole frames only, or channel alignment drifts.
		// Does nothing until SetWindow has run. A full ring drops the excess; the reader recovers through its latest-pop path.
		void StoreData(const FAudioToolkitFixedSampledSequenceView& InData)
		{
			if (!Input.IsValid() || InData.SampleData.IsEmpty())
			{
				return;
			}

			// The ring's format is stamped on every view assembled from it, so samples in another format would be mislabeled: dropped instead.
			if (!ensureMsgf(InData.NumDimensions == RequestedNumDimensions && InData.SampleRate == RequestedSampleRate, TEXT("Stored samples format (%u channels at %u Hz) does not match the ring format (%u channels at %u Hz); the samples were dropped."), InData.NumDimensions, InData.SampleRate, RequestedNumDimensions, RequestedSampleRate))
			{
				return;
			}

			Input.PushAudio(InData.SampleData.GetData(), InData.SampleData.Num());
		}

		// Receiver thread only. A one-shot read: false when nothing new is queued.
		// The read after a ring rebuild may return true with an empty view, so a borrowing receiver drops its stale view.
		bool ReadLatestData(FAudioToolkitFixedSampledSequenceView& OutData)
		{
			const bool bAdoptedNewRing = AdoptPendingRing();

			auto TryPublishEmptyView = [this, &OutData, bAdoptedNewRing]() -> bool
			{
				if (bAdoptedNewRing)
				{
					PublishEmptyView(OutData);

					return true;
				}

				return false;
			};

			if (!Output.IsValid())
			{
				return TryPublishEmptyView();
			}

			const int32 TotalSamples = AdoptedWindowSamples + AdoptedEndOffsetSamples;
			const int32 NumAvailable = Output->GetNumSamplesAvailable();
			if (NumAvailable <= 0 || TotalSamples <= 0)
			{
				return TryPublishEmptyView();
			}

			if (NumAvailable >= TotalSamples)
			{
				// Backlogged past a whole window: the newest TotalSamples are still contiguous stream, so they replace the window outright.
				const int32 NumPopped = Output->PopAudio(ConsumerBuffer.GetData(), TotalSamples, /* bUseLatestAudio */ true);
				NumValidSamples = FMath::Max(NumPopped, 0);
			}
			else
			{
				// Roll: shift the retained tail down to the front and pop the new samples straight into the freed space.
				const int32 KeepCount = FMath::Min(NumValidSamples, TotalSamples - NumAvailable);
				if (NumValidSamples > KeepCount)
				{
					FMemory::Memmove(ConsumerBuffer.GetData(), ConsumerBuffer.GetData() + (NumValidSamples - KeepCount), KeepCount * sizeof(float));
				}

				const int32 NumPopped = Output->PopAudio(ConsumerBuffer.GetData() + KeepCount, NumAvailable, /* bUseLatestAudio */ false);
				NumValidSamples = KeepCount + FMath::Max(NumPopped, 0);
			}

			if (NumValidSamples <= 0)
			{
				return TryPublishEmptyView();
			}

			// The view excludes the newest EndOffset samples, then takes up to Window before that. Partial while filling.
			const int32 EndSample = FMath::Max(0, NumValidSamples - AdoptedEndOffsetSamples);
			const int32 StartSample = FMath::Max(0, EndSample - AdoptedWindowSamples);

			OutData.SampleData = MakeArrayView(ConsumerBuffer.GetData() + StartSample, EndSample - StartSample);
			OutData.NumDimensions = AdoptedNumDimensions;
			OutData.SampleRate = AdoptedSampleRate;

			return true;
		}

	private:
		// A ring or geometry change built by a provider-side SetWindow, in flight to the receiver.
		struct FPendingRing
		{
			::Audio::FPatchOutputStrongPtr Output;
			int32 CapacitySamples = 0;
			int32 WindowSamples = 0;
			int32 EndOffsetSamples = 0;
			uint32 NumDimensions = 0;
			uint32 SampleRate = 0;
			uint32 StreamGeneration = 0;
		};

		// Provider thread only. The body of SetWindow.
		bool PublishGeometry(const int32 InWindowSamples, const int32 InEndOffsetSamples, const uint32 InNumDimensions, const uint32 InSampleRate)
		{
			const int64 RequestedTotalSamples = static_cast<int64>(InWindowSamples) + InEndOffsetSamples;
			const bool bRingWouldOverflow = RequestedTotalSamples > MaxTotalSamples;

			if (!ensureMsgf(InWindowSamples >= 0 && InEndOffsetSamples >= 0 && RequestedTotalSamples > 0 && !bRingWouldOverflow, TEXT("Inbox window request %d with end offset %d totals outside (0, %d] samples and was rejected."), InWindowSamples, InEndOffsetSamples, MaxTotalSamples))
			{
				return false;
			}

			const int32 TotalSamples = static_cast<int32>(RequestedTotalSamples);

			if (!ensureMsgf(InNumDimensions > 0 && InSampleRate > 0, TEXT("SetWindow requested with num dimensions %d and sample rate %d - rejected as both should be greater than 0."), InNumDimensions, InSampleRate))
			{
				return false;
			}

			// No change in geometry or format, can return without republishing; the current ring keeps its pending data.
			if (InWindowSamples == RequestedWindowSamples && InEndOffsetSamples == RequestedEndOffsetSamples && InNumDimensions == RequestedNumDimensions && InSampleRate == RequestedSampleRate)
			{
				return true;
			}

			const bool bNeedsNewRing = TotalSamples > RequestedCapacitySamples || InNumDimensions != RequestedNumDimensions || InSampleRate != RequestedSampleRate || !Input.IsValid();

			// Pre-sized for the maximum, so a later window change must not reallocate.
			if (bResizeLocked && bNeedsNewRing)
			{
				return false;
			}

			// A geometry-only change republishes the current ring so pending stream data survives; a rebuild replaces it below.
			::Audio::FPatchOutputStrongPtr NewOutput = CurrentOutput;

			if (bNeedsNewRing)
			{
				NewOutput = StartNewRing(TotalSamples, TotalSamples * RingSlackFactor);
			}

			RequestedWindowSamples    = InWindowSamples;
			RequestedEndOffsetSamples = InEndOffsetSamples;
			RequestedNumDimensions    = InNumDimensions;
			RequestedSampleRate       = InSampleRate;

			PublishRing(MoveTemp(NewOutput));

			return true;
		}

		// Provider thread only. Allocates a ring of InRingCapacitySamples and points Input at it; the reader's ConsumerBuffer
		// holds InCapacitySamples.
		::Audio::FPatchOutputStrongPtr StartNewRing(const int32 InCapacitySamples, const int32 InRingCapacitySamples)
		{
			::Audio::FPatchOutputStrongPtr NewOutput = MakeShared<::Audio::FPatchOutput, ESPMode::ThreadSafe>(InRingCapacitySamples);

			Input = ::Audio::FPatchInput(NewOutput);
			RequestedCapacitySamples = InCapacitySamples;

			return NewOutput;
		}

		// Provider thread only. Hands InOutput to the reader with the requested geometry and format.
		void PublishRing(::Audio::FPatchOutputStrongPtr InOutput)
		{
			CurrentOutput = InOutput;

			FPendingRing NewRing;
			NewRing.Output           = MoveTemp(InOutput);
			NewRing.CapacitySamples  = RequestedCapacitySamples;
			NewRing.WindowSamples    = RequestedWindowSamples;
			NewRing.EndOffsetSamples = RequestedEndOffsetSamples;
			NewRing.NumDimensions    = RequestedNumDimensions;
			NewRing.SampleRate       = RequestedSampleRate;
			NewRing.StreamGeneration = RequestedStreamGeneration;

			PendingRing.GetWriteBuffer() = MoveTemp(NewRing);
			PendingRing.SwapWriteBuffers();
		}

		// Receiver thread only. Swaps in a published ring, geometry change or stream clear before any is read.
		// Returns true when the borrowed view was invalidated: a ring rebuild or a stream clear.
		bool AdoptPendingRing()
		{
			if (!PendingRing.IsDirty())
			{
				return false;
			}

			PendingRing.SwapReadBuffers();
			FPendingRing& NewRing = PendingRing.Read();

			const bool bRingChanged = NewRing.Output != Output;
			const bool bStreamCleared = NewRing.StreamGeneration != AdoptedStreamGeneration;

			if (bRingChanged)
			{
				// Moved so the slot holds no ref; the old ring dies here, on this thread, when Output lets go.
				Output = MoveTemp(NewRing.Output);
				ConsumerBuffer.SetNumUninitialized(NewRing.CapacitySamples);
				NumValidSamples = 0;
				AdoptedNumDimensions = NewRing.NumDimensions;
				AdoptedSampleRate = NewRing.SampleRate;
			}
			else if (bStreamCleared)
			{
				// Stream cleared: drop the window and the pre-clear ring backlog.
				NumValidSamples = 0;

				const int32 NumAvailable = Output.IsValid() ? Output->GetNumSamplesAvailable() : 0;
				if (NumAvailable > 0 && !ConsumerBuffer.IsEmpty())
				{
					Output->PopAudio(ConsumerBuffer.GetData(), FMath::Min(NumAvailable, ConsumerBuffer.Num()), /* bUseLatestAudio */ true);
				}
			}

			AdoptedWindowSamples = NewRing.WindowSamples;
			AdoptedEndOffsetSamples = NewRing.EndOffsetSamples;
			AdoptedStreamGeneration = NewRing.StreamGeneration;

			return bRingChanged || bStreamCleared;
		}

		// Receiver thread only. An adoption freed the block the receiver's last view borrowed, so when the new ring
		// has nothing to pop yet the borrow is refreshed with an empty view rather than left dangling.
		void PublishEmptyView(FAudioToolkitFixedSampledSequenceView& OutData) const
		{
			OutData.SampleData = TArrayView<const float>();
			OutData.NumDimensions = AdoptedNumDimensions;
			OutData.SampleRate = AdoptedSampleRate;
		}

		// Holds several windows of headroom for a slow consumer; a full ring drops the newest audio (whole frames), it never laps.
		static constexpr int32 RingSlackFactor = 4;

		// The ring's read index can sit near its end and advance by one total before wrapping.
		static constexpr int32 MaxTotalSamples = TNumericLimits<int32>::Max() / (RingSlackFactor + 1);

		// Receiver thread only, once adopted from PendingRing.
		::Audio::FPatchOutputStrongPtr Output;

		// Receiver thread only. The rolling window assembled from the stream; the view handed to the receiver points here.
		TArray<float> ConsumerBuffer;

		// Receiver thread only. The adopted geometry and format.
		int32 NumValidSamples = 0;
		int32 AdoptedWindowSamples = 0;
		int32 AdoptedEndOffsetSamples = 0;
		uint32 AdoptedNumDimensions = 0;
		uint32 AdoptedSampleRate = 0;
		uint32 AdoptedStreamGeneration = 0;

		// Provider thread only.
		::Audio::FPatchInput Input;

		// Provider thread only. The live ring, kept so a geometry-only publish can re-send it unchanged.
		::Audio::FPatchOutputStrongPtr CurrentOutput;

		// The SPSC handover slot carrying each ring or geometry change from the provider thread to the receiver thread.
		TTripleBuffer<FPendingRing> PendingRing;

		// Provider thread only. Dedupes publishes so unchanged geometry and format never republish.
		int32 RequestedCapacitySamples = 0;
		int32 RequestedWindowSamples = 0;
		int32 RequestedEndOffsetSamples = 0;
		uint32 RequestedNumDimensions = 0;
		uint32 RequestedSampleRate = 0;
		uint32 RequestedStreamGeneration = 0;

		// Blocks any further reallocation.
		bool bResizeLocked = false;
	};
}
