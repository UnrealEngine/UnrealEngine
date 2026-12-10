// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "DSP/AlignedBuffer.h"
#include "DSP/AudioBufferLifetime.h"
#include "MetasoundAudioBufferLifetime.h"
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
				, DeliveredTable(ShouldAudioBuffersUseTable() ? InSettings.GetAudioBufferTable() : nullptr)
			{
				// Same check SetAudioBufferTable makes - a returned table issues no handles.
				checkf(DeliveredTable == nullptr || DeliveredTable->IsActive(),
					TEXT("Constructing against an audio buffer table that is not active."));

				// A table-backed buffer's samples live in a row, so until it is written there is nothing to hold.
				if (DeliveredTable == nullptr)
				{
					Buffer.AddZeroed(NumSamples);
				}
			}

			FAudioBuffer() = default;

			// FGraphOperator calls this at Reset. Construction goes through FOperatorSettings.
			METASOUNDGRAPHCORE_API void SetAudioBufferTable(Audio::FAudioBufferTable* InAudioBufferTable);

			// Deep copies the samples. Explicit because a memberwise copy would hand two buffers the same row.
			METASOUNDGRAPHCORE_API FAudioBuffer(const FAudioBuffer& InOther);
			METASOUNDGRAPHCORE_API FAudioBuffer& operator=(const FAudioBuffer& InOther);

			METASOUNDGRAPHCORE_API TArrayView<const float> GetView() const;

			// Always returns a full block: the buffer's own samples, or zeros when it has none. Only for DSP
			// whose state has to keep running through silence (filters, delays, oscillators, ramps) and that
			// indexes its input by block length. Everything else should call GetView() and treat an empty view
			// as the silence it is, which lets it skip the work entirely.
			UE_INTERNAL METASOUNDGRAPHCORE_API TArrayView<const float> GetViewOrSilence() const;

			/** The write path. Separate from GetView() so that intent, rather than the constness of the
			 *  object, decides whether a caller is treated as a writer. */
			METASOUNDGRAPHCORE_API TArrayView<float> GetOrCreateView();

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_READ_ACCESSOR_MESSAGE)
			inline const float* GetData() const
			{
				// Inline storage is emptied once a row is bound, so this answers null on a table-backed
				// buffer while Num() still reports the block size. Use GetView/GetOrCreateView.
				ensureMsgf(!Handle.IsBound(), TEXT("Legacy accessor on a table-backed MetaSound audio buffer."));
				MaterializeLegacyStorage();
				CheckNumUnchanged();
				return Buffer.GetData();
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_WRITE_ACCESSOR_MESSAGE)
			inline float* GetData()
			{
				// Inline storage is emptied once a row is bound, so this answers null on a table-backed
				// buffer while Num() still reports the block size. Use GetView/GetOrCreateView.
				ensureMsgf(!Handle.IsBound(), TEXT("Legacy accessor on a table-backed MetaSound audio buffer."));
				MaterializeLegacyStorage();
				CheckNumUnchanged();
				return Buffer.GetData();
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_NUM_MESSAGE)
			inline int32 Num() const
			{
				CheckNumUnchanged();
				return NumSamples;
			}

			// What a node gates its fast path on.
			[[nodiscard]] METASOUNDGRAPHCORE_API bool IsTableBacked() const;

			// No samples this block: the row was released, or nothing ever wrote the buffer. GetView() still reads
			// silence for the latter, so this, not an empty view, is what a node checks to leave its own output absent.
			[[nodiscard]] METASOUNDGRAPHCORE_API bool IsAbsent() const;

			// The host reads this output after execute, so its row survives RecycleAllRows(KeepRetained); the next RecycleAllRows frees it.
			METASOUNDGRAPHCORE_API void SetRetained(const bool bInRetained = true);

			inline void SetPredictedConsumers(int32 InPredictedConsumers)
			{
				PredictedConsumers = InPredictedConsumers;
			}

			[[nodiscard]] inline int32 GetPredictedConsumers() const
			{
				return PredictedConsumers;
			}

			// The destination ends up holding the source's samples: shared when both are on one live table, copied when
			// the buffer table modes mix, and absent when the source is.
			METASOUNDGRAPHCORE_API static void Forward(const FAudioBuffer& InSource, FAudioBuffer& InOutDestination);

			METASOUNDGRAPHCORE_API static void ForwardFrom(Audio::FAudioBufferTable& InTable, const Audio::FAudioBufferHandle& InSourceHandle, FAudioBuffer& InOutDestination);

			METASOUNDGRAPHCORE_API static void ForwardTo(const FAudioBuffer& InSource, Audio::FAudioBufferTable& InTable, Audio::FAudioBufferHandle& InOutDestinationHandle);

			METASOUNDGRAPHCORE_API static bool GatherHandlesForWrite(TArrayView<FAudioBuffer* const> InBuffers, Audio::FAudioBufferTable& InTable, Audio::TStackAudioBufferWriteHandles<>& OutHandles);

			METASOUNDGRAPHCORE_API static void GatherHandlesForRead(TArrayView<const FAudioBuffer* const> InBuffers, Audio::TStackAudioBufferHandles<>& OutHandles);

			[[nodiscard]] METASOUNDGRAPHCORE_API static bool CanClaim(const FAudioBuffer& InBuffer);

			METASOUNDGRAPHCORE_API static void Claim(const FAudioBuffer& InSource, FAudioBuffer& InOutDestination);

			// Claims the source's row when nothing else reads it, otherwise copies it in (silence for an absent source).
			// Returns the destination's writable samples either way.
			[[nodiscard]] METASOUNDGRAPHCORE_API static TArrayView<float> ClaimOrCopy(const FAudioBuffer& InSource, FAudioBuffer& InOutDestination);

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_READ_ACCESSOR_MESSAGE)
			inline operator const Audio::FAlignedFloatBuffer& () const
			{
				// Inline storage is emptied once a row is bound, so this answers null on a table-backed
				// buffer while Num() still reports the block size. Use GetView/GetOrCreateView.
				ensureMsgf(!Handle.IsBound(), TEXT("Legacy accessor on a table-backed MetaSound audio buffer."));
				MaterializeLegacyStorage();
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_WRITE_ACCESSOR_MESSAGE)
			inline operator Audio::FAlignedFloatBuffer& ()
			{
				// Inline storage is emptied once a row is bound, so this answers null on a table-backed
				// buffer while Num() still reports the block size. Use GetView/GetOrCreateView.
				ensureMsgf(!Handle.IsBound(), TEXT("Legacy accessor on a table-backed MetaSound audio buffer."));
				MaterializeLegacyStorage();
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_READ_ACCESSOR_MESSAGE)
			inline operator TArrayView<const float> () const
			{
				// Inline storage is emptied once a row is bound, so this answers null on a table-backed
				// buffer while Num() still reports the block size. Use GetView/GetOrCreateView.
				ensureMsgf(!Handle.IsBound(), TEXT("Legacy accessor on a table-backed MetaSound audio buffer."));
				MaterializeLegacyStorage();
				CheckNumUnchanged();
				return Buffer;
			}

			UE_METASOUND_DEPRECATED_ACCESSOR(UE_METASOUND_WRITE_ACCESSOR_MESSAGE)
			inline operator TArrayView<float> ()
			{
				// Inline storage is emptied once a row is bound, so this answers null on a table-backed
				// buffer while Num() still reports the block size. Use GetView/GetOrCreateView.
				ensureMsgf(!Handle.IsBound(), TEXT("Legacy accessor on a table-backed MetaSound audio buffer."));
				MaterializeLegacyStorage();
				CheckNumUnchanged();
				return Buffer;
			}

			// Releases the row rather than memsetting - declaring silence stops costing one. Invalidates any
			// view previously returned by GetView/GetOrCreateView.
			METASOUNDGRAPHCORE_API void Zero();

		private:
			// Non-const table from a const buffer: a read still goes through the table. Null once that
			// table has gone back to the pool.
			[[nodiscard]] Audio::FAudioBufferTable* GetLiveTable() const;

			[[nodiscard]] Audio::FAudioBufferTable* BindToWritableTable();

			static TArrayView<float> CopyInto(TArrayView<const float> InSamples, FAudioBuffer& InOutDestination);

			// Never written and holding nothing, with or without a table: reads see shared silence.
			[[nodiscard]] inline bool IsUnwrittenBuffer() const
			{
				return !Handle.IsBound() && Buffer.IsEmpty() && NumSamples > 0;
			}

			// The legacy accessors hand out the container itself, so an unwritten buffer gets the block of zeros
			// they always saw.
			inline void MaterializeLegacyStorage() const
			{
				if (IsUnwrittenBuffer())
				{
					Buffer.SetNumZeroed(NumSamples, EAllowShrinking::No);
				}
			}

			inline void CheckNumUnchanged() const
			{
#if METASOUNDGRAPHCORE_CHECKAUDIONUM
				UE_CLOGF(!Handle.IsBound() && !IsUnwrittenBuffer() && NumSamples != Buffer.Num(), LogMetaSound, Error, "MetaSound audio buffer size change detected.  Audio Buffers should not be resized.");
#endif
			}

			// Mutable only so a const legacy read can materialize the zeros an unwritten buffer never held.
			mutable Audio::FAlignedFloatBuffer Buffer;
			Audio::FAudioBufferHandle Handle;

			int32 NumSamples = 0;

			int32 PredictedConsumers = 0;

			bool bRetained = false;

			Audio::FAudioBufferTable* DeliveredTable = nullptr;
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

	/** As MakeAudioBufferViews, but an absent buffer reads as a full block of silence, for DSP that needs every channel's samples. */
	template<int32 MaxInlineChannels = 8, typename RangeType>
	TStackAudioBufferViews<MaxInlineChannels> MakeAudioBufferViewsOrSilence(const RangeType& InBuffers)
	{
		TStackAudioBufferViews<MaxInlineChannels> Views;
		Views.Reserve(InBuffers.Num());
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		for (const auto& Buffer : InBuffers)
		{
			Views.Add(Buffer->GetViewOrSilence());
		}
		PRAGMA_ENABLE_INTERNAL_WARNINGS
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
