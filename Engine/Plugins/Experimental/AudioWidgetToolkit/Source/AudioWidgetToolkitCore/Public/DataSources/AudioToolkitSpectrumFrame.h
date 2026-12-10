// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/CircularQueue.h"
#include "DataProviders/AudioToolkitDataChannel.h"
#include "Interfaces/IAudioDataProviderHandle.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::Audio::WidgetToolkit
{
	/**
	 * One spectrum of a block of audio: a power value (squared magnitude) per frequency.
	 * The values are the analyzer's raw power values.
	 * A widget applies window compensation and smoothing and converts to dB when it draws.
	 * The frame carries the window compensation gain, which the AudioWidgets spectrum analyzer applies and its spectrogram does not.
	 * An empty frame means the analysis started over or stopped, or that a cross-thread reader missed frames, and a widget clears what it shows.
	 * Timestamps keep counting across missed frames.
	 */
	struct FAudioToolkitSpectrumFrame
	{
		// Power value of each frequency, low to high.
		TArray<float> PowerValues;

		// Center frequency of each power value in Hz, shared by the frames of one analysis setup.
		TSharedPtr<const TArray<float>> CenterFrequencies;

		// True when the center frequencies are spaced evenly in log frequency (constant-Q); false when spaced evenly in Hz (FFT).
		bool bLogSpacedFrequencies = false;

		// Time of the frame in seconds, counted from the samples the analysis has read since it started over.
		double TimestampSeconds = 0.0;

		// Sample rate of the analyzed audio.
		uint32 SampleRate = 0;

		// Multiplying the power values by this undoes the power the analysis window takes off.
		// It is the mean square of DC before the window over its mean square after, and 1 for no window.
		float WindowPowerGain = 1.0f;

		bool IsEmpty() const
		{
			return PowerValues.IsEmpty();
		}

		// Lowest and highest center frequency; 0 for an empty frame.
		float GetMinFrequency() const
		{
			return CenterFrequencies.IsValid() && !CenterFrequencies->IsEmpty() ? (*CenterFrequencies)[0] : 0.0f;
		}

		float GetMaxFrequency() const
		{
			return CenterFrequencies.IsValid() && !CenterFrequencies->IsEmpty() ? CenterFrequencies->Last() : 0.0f;
		}
	};

	// Identity for a spectrum frame.
	template <>
	struct TAudioDataTypeId<FAudioToolkitSpectrumFrame>
	{
		static FName Get()
		{
			static const FName Id(TEXT("AudioWidgetToolkit.SpectrumFrame"));

			return Id;
		}
	};

	/**
	 * Frame inbox: hands every frame to the reader once and in order, so a reader on another thread misses no frames.
	 * SPSC: one provider side calls StoreData and ClearStream, and one reader side calls ReadLatestData.
	 * Each side is one thread, or tasks that run one at a time such as a UE::Tasks pipe's.
	 * An empty frame, a ClearStream and a full queue each start the stream over: the reader gets the frames already queued, then an empty frame.
	 * A full queue also drops the frame being stored.
	 */
	template <>
	class TAudioDataChannel<FAudioToolkitSpectrumFrame>
	{
	public:
		// Frames the reader may fall behind by: over a second at 10 ms per frame.
		// One less than a power of two, as the queue keeps one slot free.
		static constexpr uint32 MaxQueuedFrames = 127;

		TAudioDataChannel()
			: Queue(MaxQueuedFrames + 1)
		{
		}

		// Call on the provider side.
		// A frame owns its values and shares its const frequencies, so the queued copy is safe to read.
		void StoreData(const FAudioToolkitSpectrumFrame& InData)
		{
			// The reader only frees slots, so a queue seen with room keeps it until the frame is stored.
			if (InData.IsEmpty() || Queue.IsFull())
			{
				StartOver();
				return;
			}

			Queue.Enqueue(FQueuedFrame{ WriterGeneration, InData });
		}

		// Call on the provider side.
		// The reader gets the frames already queued, then an empty frame.
		void ClearStream()
		{
			StartOver();
		}

		// Call on the reader side.
		// Reads the oldest unread frame, or an empty frame where the stream started over.
		// False when nothing new is queued; read until false to get every frame.
		bool ReadLatestData(FAudioToolkitSpectrumFrame& OutData)
		{
			// Loaded before the queue is checked, so frames queued before the latest start over are seen first.
			const uint32 LatestGeneration = Generation.load(std::memory_order_acquire);
			const FQueuedFrame* const NextFrame = Queue.Peek();
			const uint32 NextGeneration = NextFrame != nullptr ? NextFrame->Generation : LatestGeneration;

			if (NextGeneration != ReaderGeneration)
			{
				ReaderGeneration = NextGeneration;
				OutData = FAudioToolkitSpectrumFrame();

				return true;
			}

			if (NextFrame == nullptr)
			{
				return false;
			}

			FQueuedFrame Dequeued;
			Queue.Dequeue(Dequeued);
			OutData = MoveTemp(Dequeued.Frame);

			return true;
		}

	private:
		struct FQueuedFrame
		{
			// The stream generation the frame belongs to.
			uint32 Generation = 0;
			FAudioToolkitSpectrumFrame Frame;
		};

		// Call on the provider side.
		// Frames stored after this carry the next generation.
		void StartOver()
		{
			++WriterGeneration;
			Generation.store(WriterGeneration, std::memory_order_release);
		}

		TCircularQueue<FQueuedFrame> Queue;

		// The writer's current generation, published to the reader.
		std::atomic<uint32> Generation{ 0 };

		// Provider side only.
		uint32 WriterGeneration = 0;

		// Reader side only.
		// The generation of the last frame read.
		uint32 ReaderGeneration = 0;
	};
}
