// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "DSP/AlignedBuffer.h"
#include "MetasoundGraphCoreModule.h"
#include "MetasoundDataReferenceMacro.h"
#include "MetasoundLog.h"
#include "MetasoundOperatorSettings.h"

/** Define which determines whether to check that the size of the audio buffer has not changed since initialization */
#define METASOUNDGRAPHCORE_CHECKAUDIONUM !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

/**
 * On by default. A module that needs time to convert can silence it from its Build.cs with
 * PrivateDefinitions.Add("UE_VALIDATE_METASOUND_BUFFER_API=0").
 */
#ifndef UE_VALIDATE_METASOUND_BUFFER_API
	#define UE_VALIDATE_METASOUND_BUFFER_API 1
#endif

#if UE_VALIDATE_METASOUND_BUFFER_API
	#define UE_METASOUND_DEPRECATED_ACCESSOR(Message) UE_DEPRECATED(6.0, Message)
#else
	#define UE_METASOUND_DEPRECATED_ACCESSOR(Message)
#endif

#define UE_METASOUND_READ_ACCESSOR_MESSAGE "Use GetView() for reads."
#define UE_METASOUND_WRITE_ACCESSOR_MESSAGE "Use GetOrCreateView(), and only when writing."
#define UE_METASOUND_NUM_MESSAGE "Use GetView().Num() for the resident length, or FOperatorSettings::GetNumFramesPerBlock() for the block size."

namespace Metasound
{
	/**  FAudioBuffer
	 *
	 * FAudioBuffer is the default buffer for passing audio data between nodes. It should not be resized.
	 *
	 * Reads go through GetView(), writes through GetOrCreateView(). Take the view fresh each block:
	 * the backing memory is stable today, but that guarantee is being withdrawn ahead of sparse
	 * buffers, so anything holding a view or pointer across Execute calls will need revisiting.
	 *
	 * The view carries its own length, and that length is the only one worth trusting - an absent
	 * buffer is an empty view, not a block of zeros. A caller that wants the block size regardless
	 * of what is resident should ask FOperatorSettings.
	 */
	class FAudioBuffer
	{
		public:
			/** Create an FAudioBuffer with a specific number of samples.
			 *
			 * @param InNumSamples - Number of samples in buffer.
			 */
			explicit FAudioBuffer(int32 InNumSamples)
				: NumSamples(InNumSamples)
			{
				Buffer.AddZeroed(NumSamples);
			}

			/**
			 * This is the constructor used by the frontend.
			 */
			FAudioBuffer(const FOperatorSettings& InSettings)
				: NumSamples(InSettings.GetNumFramesPerBlock())
			{
				Buffer.AddZeroed(NumSamples);
			}

			FAudioBuffer() = default;

			/** The read path. */
			inline TArrayView<const float> GetView() const
			{
				CheckNumUnchanged();
				return Buffer;
			}

			/** The write path. Separate from GetView() so that intent, rather than the constness of the
			 *  object, decides whether a caller is treated as a writer. */
			inline TArrayView<float> GetOrCreateView()
			{
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_READ_ACCESSOR_MESSAGE)
			inline const float* GetData() const
			{
				CheckNumUnchanged();
				return Buffer.GetData();
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_WRITE_ACCESSOR_MESSAGE)
			inline float* GetData()
			{
				CheckNumUnchanged();
				return Buffer.GetData();
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_NUM_MESSAGE)
			inline int32 Num() const
			{
				CheckNumUnchanged();
				return NumSamples;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_READ_ACCESSOR_MESSAGE)
			inline operator const Audio::FAlignedFloatBuffer& () const
			{
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_WRITE_ACCESSOR_MESSAGE)
			inline operator Audio::FAlignedFloatBuffer& ()
			{
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_READ_ACCESSOR_MESSAGE)
			inline operator TArrayView<const float> () const
			{
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_WRITE_ACCESSOR_MESSAGE)
			inline operator TArrayView<float> ()
			{
				CheckNumUnchanged();
				return Buffer;
			}

			inline void Zero()
			{
				if (Buffer.Num() > 0)
				{
					FMemory::Memset(Buffer.GetData(), 0, sizeof(float) * Buffer.Num());
				}
			}

		private:

			inline void CheckNumUnchanged() const
			{
#if METASOUNDGRAPHCORE_CHECKAUDIONUM
				UE_CLOGF(NumSamples != Buffer.Num(), LogMetaSound, Error, "MetaSound audio buffer size change detected.  Audio Buffers should not be resized.");
#endif
			}

			Audio::FAlignedFloatBuffer Buffer;

			int32 NumSamples = 0;
	};

	DECLARE_METASOUND_DATA_REFERENCE_TYPES(FAudioBuffer, METASOUNDGRAPHCORE_API, FAudioBufferTypeInfo, FAudioBufferReadRef, FAudioBufferWriteRef);

	/** Inline array of read views, sized for the channel counts the audio nodes register. */
	template<int32 MaxInlineChannels = 8>
	using TStackAudioBufferViews = TArray<TArrayView<const float>, TInlineAllocator<MaxInlineChannels>>;

	/** Inline array of write views, sized for the channel counts the audio nodes register. */
	template<int32 MaxInlineChannels = 8>
	using TStackAudioBufferWriteViews = TArray<TArrayView<float>, TInlineAllocator<MaxInlineChannels>>;

	/** Gathers the read views of a range of audio buffer references, for the DSP routines that take a set of
	 *  channels. Build it per Execute: views are taken fresh each block and must not be cached. */
	template<int32 MaxInlineChannels = 8, typename RangeType>
	TStackAudioBufferViews<MaxInlineChannels> MakeAudioBufferViews(const RangeType& InBuffers)
	{
		TStackAudioBufferViews<MaxInlineChannels> Views;
		Views.Reserve(InBuffers.Num());
		for (const auto& Buffer : InBuffers)
		{
			Views.Add(Buffer->GetView());
		}
		return Views;
	}

	/** Gathers the write views of a range of audio buffer references, for the DSP routines that write a set
	 *  of channels. Build it per Execute: views are taken fresh each block and must not be cached. */
	template<int32 MaxInlineChannels = 8, typename RangeType>
	TStackAudioBufferWriteViews<MaxInlineChannels> MakeAudioBufferWriteViews(const RangeType& InBuffers)
	{
		TStackAudioBufferWriteViews<MaxInlineChannels> Views;
		Views.Reserve(InBuffers.Num());
		for (const auto& Buffer : InBuffers)
		{
			Views.Add(Buffer->GetOrCreateView());
		}
		return Views;
	}


	// This empty base class is used so that we can specialize various nodes (Send, Receive, etc.) for subclasses of IAudioDatatype.
	class IAudioDataType
	{
		/**
		 * Audio datatypes require the following member functions:
		 * int32 GetNumChannels() const { return NumChannels; }
		 *
		 * int32 GetMaxNumChannels() const { return MaxNumChannels; }

		 * const TArrayView<const FAudioBufferReadRef> GetBuffers() const { return ReadableBuffers; }

		 * const TArrayView<const FAudioBufferWriteRef> GetBuffers() { return WritableBuffers; }
		 */
	};
};

#undef UE_METASOUND_DEPRECATED_ACCESSOR
#undef UE_METASOUND_READ_ACCESSOR_MESSAGE
#undef UE_METASOUND_WRITE_ACCESSOR_MESSAGE
#undef UE_METASOUND_NUM_MESSAGE
