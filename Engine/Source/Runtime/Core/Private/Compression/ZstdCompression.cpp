// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compression/ZstdCompression.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "AutoRTFM.h"
#include "Compression/ZstdDictionary.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeRWLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/NoDestroy.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

THIRD_PARTY_INCLUDES_START
#include "ZstdUE.h"
#include "zstd.h"
#if WITH_ZSTD_DICTIONARY_TRAINING
#define ZDICT_STATIC_LINKING_ONLY
#include "zdict.h"
#endif
THIRD_PARTY_INCLUDES_END

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogZstd, Log, All);

LLM_DEFINE_TAG(Zstd);

// zstd's allocator, which ZstdUE.h declares.

void* UE_ZstdMalloc(size_t Size)
{
	LLM_SCOPE_BYTAG(Zstd);
	return FMemory::Malloc(Size);
}

void* UE_ZstdCalloc(size_t Count, size_t Size)
{
	size_t TotalSize = 0;
	if (!FMath::MultiplyAndCheckForOverflow(Count, Size, TotalSize))
	{
		return nullptr;
	}
	LLM_SCOPE_BYTAG(Zstd);
	return FMemory::MallocZeroed(TotalSize);
}

void UE_ZstdFree(void* Ptr)
{
	FMemory::Free(Ptr);
}

// Reads the CPU's features once at startup. They don't change, and zstd otherwise runs CPUID for each context it creates.
static const struct FZstdCpuFeaturesReader
{
	FZstdCpuFeaturesReader()
	{
		UE_ZstdReadCpuFeatures();
	}
} GZstdCpuFeaturesReader;

namespace UE::Compression::Zstd
{
	struct FRegisteredDictionary
	{
		FRegisteredDictionary() = default;

		/** Removes the dictionary from the registry. */
		~FRegisteredDictionary();

		UE_NONCOPYABLE(FRegisteredDictionary);

		/** The ID in the dictionary's header. */
		uint32 Id = 0;
		TArray<uint8> Bytes;
		/** Prepared by zstd for decompression. Refers to Bytes. */
		ZSTD_DDict* DecompressionDictionary = nullptr;
		/** Prepared by zstd for compression at each level used. Each refers to Bytes. The registry's lock guards the map. */
		TMap<int32, ZSTD_CDict*> CompressionDictionaries;
	};
}

namespace UE::Compression::Private::Zstd
{
	namespace
	{
		// zstd's fastest standard level.
		constexpr int32 SpeedLevel = 1;
		// The highest level below the ones zstd calls ultra.
		constexpr int32 SizeLevel = 19;

		// Fits the context that zstd makes at SpeedLevel for an input of any size.
		constexpr size_t MaxKeptContextSize = 640 * 1024;

		/**
		 * A SpeedLevel compression context kept between calls, since creating one allocates and clears its tables. Null while a thread uses it.
		 * The other levels don't use it, since zstd's contexts at those levels can exceed MaxKeptContextSize.
		 */
		std::atomic<ZSTD_CCtx*> GKeptCompressionContext{nullptr};

		/** Returns the kept context if the level is SpeedLevel and no thread is using it, and a new context otherwise. Thread-safe. */
		[[nodiscard]] ZSTD_CCtx* AcquireCompressionContext(int32 Level)
		{
			ZSTD_CCtx* Context = Level == SpeedLevel ? GKeptCompressionContext.exchange(nullptr) : nullptr;
			return Context ? Context : ZSTD_createCCtx();
		}

		/**
		 * Keeps the context for the next call if the level is SpeedLevel, no context is kept and the context is no larger than
		 * MaxKeptContextSize. Frees the context otherwise. Thread-safe.
		 */
		void ReleaseCompressionContext(ZSTD_CCtx* Context, int32 Level)
		{
			const bool bCanKeep = Level == SpeedLevel && ZSTD_sizeof_CCtx(Context) <= MaxKeptContextSize;
			ZSTD_CCtx* Expected = nullptr;
			if (!bCanKeep || !GKeptCompressionContext.compare_exchange_strong(Expected, Context))
			{
				ZSTD_freeCCtx(Context);
			}
		}

		using UE::Compression::Zstd::FRegisteredDictionary;

		/**
		 * The registered dictionaries by ID. Thread-safe.
		 * A dictionary is registered while a shared pointer to it exists. Register() returns one for each registration, and Find() returns one
		 * that the caller keeps while it uses the dictionary.
		 */
		class FDictionaryRegistry
		{
		public:
			/**
			 * Registers a copy of the dictionary and returns it, or returns the registered dictionary that has the same bytes.
			 * Returns null if the bytes can't be registered.
			 */
			[[nodiscard]] TSharedPtr<FRegisteredDictionary> Register(TConstArrayView<uint8> Bytes)
			{
				const uint32 Id = ZSTD_getDictID_fromDict(Bytes.GetData(), Bytes.Num());
				if (Id == 0)
				{
					UE_LOGF(LogZstd, Error, "Zstd can't register data that is not a zstd dictionary");
					return nullptr;
				}
				if (!UE::Compression::Zstd::IsValidDictionaryId(Id))
				{
					UE_LOGF(LogZstd, Error, "Zstd can't register a dictionary with ID %u: IDs from %u to %u are valid", Id,
						UE::Compression::Zstd::FirstDictionaryId, UE::Compression::Zstd::LastDictionaryId);
					return nullptr;
				}

				// Prepare it outside the lock, so that other threads don't wait for the lock while zstd works.
				const TSharedRef<FRegisteredDictionary> Dictionary = MakeShared<FRegisteredDictionary>();
				Dictionary->Id = Id;
				Dictionary->Bytes = Bytes;
				Dictionary->DecompressionDictionary = ZSTD_createDDict_byReference(Dictionary->Bytes.GetData(), Dictionary->Bytes.Num());
				if (!Dictionary->DecompressionDictionary)
				{
					UE_LOGF(LogZstd, Error, "Zstd can't load the dictionary with ID %u", Id);
					return nullptr;
				}

				// Declare this outside the lock's scope, since releasing the last reference to a dictionary takes the lock.
				TSharedPtr<FRegisteredDictionary> Existing;
				{
					FWriteScopeLock Lock(RWLock);
					TWeakPtr<FRegisteredDictionary>& Entry = Dictionaries.FindOrAdd(Id);
					Existing = Entry.Pin();
					if (!Existing)
					{
						Entry = Dictionary;
						return Dictionary;
					}
				}
				if (Bytes != Existing->Bytes)
				{
					UE_LOGF(LogZstd, Error, "Zstd can't register a dictionary with ID %u: a different one has that ID", Id);
					return nullptr;
				}
				return Existing;
			}

			/** Removes the entry for the ID if no shared pointer to the entry's dictionary exists. */
			void RemoveExpired(uint32 Id)
			{
				FWriteScopeLock Lock(RWLock);
				if (const TWeakPtr<FRegisteredDictionary>* Entry = Dictionaries.Find(Id); Entry && !Entry->IsValid())
				{
					Dictionaries.Remove(Id);
				}
			}

			[[nodiscard]] bool Contains(uint32 Id) const
			{
				FReadScopeLock Lock(RWLock);
				const TWeakPtr<FRegisteredDictionary>* Entry = Dictionaries.Find(Id);
				return Entry && Entry->IsValid();
			}

			/** Returns the dictionary registered with the ID, or null. */
			[[nodiscard]] TSharedPtr<FRegisteredDictionary> Find(uint32 Id) const
			{
				FReadScopeLock Lock(RWLock);
				const TWeakPtr<FRegisteredDictionary>* Entry = Dictionaries.Find(Id);
				return Entry ? Entry->Pin() : TSharedPtr<FRegisteredDictionary>();
			}

			/** Returns the dictionary prepared for compression at the level, preparing it on first use; null if it can't. */
			[[nodiscard]] const ZSTD_CDict* FindCompressionDictionary(FRegisteredDictionary& Dictionary, int32 Level)
			{
				{
					FReadScopeLock Lock(RWLock);
					if (ZSTD_CDict* const* Prepared = Dictionary.CompressionDictionaries.Find(Level))
					{
						return *Prepared;
					}
				}

				// Explicit parameters make zstd use the prepared dictionary for inputs of every size. Given a level instead, zstd prepares
				// the dictionary again for each large input.
				const ZSTD_compressionParameters Parameters = ZSTD_getCParams(Level, /*estimatedSrcSize*/ 0, Dictionary.Bytes.Num());
				ZSTD_CDict* Prepared = ZSTD_createCDict_advanced(Dictionary.Bytes.GetData(), Dictionary.Bytes.Num(), ZSTD_dlm_byRef, ZSTD_dct_auto,
					Parameters, ZSTD_defaultCMem);
				if (!Prepared)
				{
					return nullptr;
				}

				const ZSTD_CDict* Stored = nullptr;
				{
					FWriteScopeLock Lock(RWLock);
					ZSTD_CDict*& Slot = Dictionary.CompressionDictionaries.FindOrAdd(Level);
					if (!Slot)
					{
						Slot = Prepared;
						Prepared = nullptr;
					}
					Stored = Slot;
				}
				// Another thread stored one first.
				ZSTD_freeCDict(Prepared);
				return Stored;
			}

		private:
			mutable FRWLock RWLock;
			TMap<uint32, TWeakPtr<FRegisteredDictionary>> Dictionaries;
		};

		FDictionaryRegistry& GetDictionaryRegistry()
		{
			// Never destroyed: threads may still be decompressing at exit.
			static TNoDestroy<FDictionaryRegistry> Registry;
			return *Registry;
		}
	}

	static int32 GetCompressionLevel(ECompressionFlags Flags)
	{
		if ((Flags & COMPRESS_BiasSize) || (Flags & COMPRESS_ForPackaging))
		{
			return SizeLevel;
		}
		if (Flags & COMPRESS_BiasSpeed)
		{
			return SpeedLevel;
		}
		return ZSTD_CLEVEL_DEFAULT;
	}

	TOptional<int64> GetCompressedBufferSize(int64 UncompressedSize)
	{
		if (IntFitsIn<size_t>(UncompressedSize))
		{
			const size_t Bound = ZSTD_compressBound(static_cast<size_t>(UncompressedSize));
			if (!ZSTD_isError(Bound) && IntFitsIn<int64>(Bound))
			{
				return static_cast<int64>(Bound);
			}
		}
		UE_LOGF(LogZstd, Error, "Zstd can't compress 0x%llx bytes", UncompressedSize);
		return {};
	}

	bool Compress(void* CompressedBuffer, int64& CompressedSize, const void* UncompressedBuffer, int64 UncompressedSize,
		ECompressionFlags Flags, uintptr_t CompressionData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Zstd.Compress);
		if (!IntFitsIn<size_t>(UncompressedSize) || !IntFitsIn<size_t>(CompressedSize))
		{
			UE_LOGF(LogZstd, Error, "Zstd can't compress 0x%llx bytes into 0x%llx", UncompressedSize, CompressedSize);
			return false;
		}

		// Other values mean no dictionary: FArchive, for one, passes the zlib bit window to every format.
		const uint32 DictionaryId = UE::Compression::Zstd::IsValidDictionaryId(CompressionData) ? static_cast<uint32>(CompressionData) : 0;
		const int32 Level = GetCompressionLevel(Flags);
		bool bFoundDictionary = true;
		size_t Result = 0;
		// Other threads use the dictionary registry and the kept context, so an aborted transaction must not roll them back. The code that
		// uses them runs outside any transaction, which also leaves the output buffer as written when a transaction aborts.
		UE_AUTORTFM_OPEN
		{
			const TSharedPtr<FRegisteredDictionary> Dictionary = DictionaryId != 0 ? GetDictionaryRegistry().Find(DictionaryId)
				: TSharedPtr<FRegisteredDictionary>();
			const ZSTD_CDict* Prepared = Dictionary ? GetDictionaryRegistry().FindCompressionDictionary(*Dictionary, Level) : nullptr;
			bFoundDictionary = DictionaryId == 0 || Prepared != nullptr;
			if (bFoundDictionary)
			{
				ZSTD_CCtx* Context = AcquireCompressionContext(Level);
				ZSTD_CCtx_reset(Context, ZSTD_reset_session_and_parameters);
				ZSTD_CCtx_setParameter(Context, ZSTD_c_compressionLevel, Level);
				// A checksum catches data that was compressed with other dictionary bytes under the same ID.
				ZSTD_CCtx_setParameter(Context, ZSTD_c_checksumFlag, Prepared ? 1 : 0);
				ZSTD_CCtx_refCDict(Context, Prepared);
				Result = ZSTD_compress2(Context, CompressedBuffer, static_cast<size_t>(CompressedSize), UncompressedBuffer,
					static_cast<size_t>(UncompressedSize));
				ReleaseCompressionContext(Context, Level);
			}
		};

		if (!bFoundDictionary)
		{
			UE_LOGF(LogZstd, Error, "Zstd has no dictionary with ID %u, or failed to prepare it at level %d", DictionaryId, Level);
			return false;
		}
		if (ZSTD_isError(Result))
		{
			// Some callers offer a buffer smaller than the bound to find out whether the data compresses.
			if (ZSTD_getErrorCode(Result) == ZSTD_error_dstSize_tooSmall)
			{
				UE_LOGF(LogZstd, Verbose, "Zstd output of 0x%llx bytes is larger than the buffer of 0x%llx", UncompressedSize, CompressedSize);
			}
			else
			{
				UE_LOGF(LogZstd, Error, "Zstd failed to compress 0x%llx bytes at level %d: %hs", UncompressedSize, Level, ZSTD_getErrorName(Result));
			}
			return false;
		}
		CompressedSize = static_cast<int64>(Result);
		return true;
	}

	bool Uncompress(void* UncompressedBuffer, int64 UncompressedSize, const void* CompressedBuffer, int64 CompressedSize)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Zstd.Uncompress);
		if (!IntFitsIn<size_t>(UncompressedSize) || !IntFitsIn<size_t>(CompressedSize))
		{
			UE_LOGF(LogZstd, Error, "Zstd can't decompress 0x%llx bytes into 0x%llx", CompressedSize, UncompressedSize);
			return false;
		}

		bool bIsOneFrame = false;
		bool bFoundDictionary = true;
		uint32 DictionaryId = 0;
		size_t Result = 0;
		UE_AUTORTFM_OPEN
		{
			// Compress() writes one frame. Skippable frames and several frames in a row are refused: the dictionary lookup below reads
			// the first frame only.
			const size_t InputSize = static_cast<size_t>(CompressedSize);
			ZSTD_FrameHeader Header;
			bIsOneFrame = ZSTD_getFrameHeader(&Header, CompressedBuffer, InputSize) == 0 && Header.frameType == ZSTD_frame
				&& ZSTD_findFrameCompressedSize(CompressedBuffer, InputSize) == InputSize;
			if (bIsOneFrame)
			{
				DictionaryId = Header.dictID;
				const TSharedPtr<FRegisteredDictionary> Dictionary = DictionaryId != 0 ? GetDictionaryRegistry().Find(DictionaryId)
					: TSharedPtr<FRegisteredDictionary>();
				bFoundDictionary = DictionaryId == 0 || Dictionary.IsValid();
				if (bFoundDictionary)
				{
					ZSTD_DCtx* Context = ZSTD_createDCtx();
					Result = ZSTD_decompress_usingDDict(Context, UncompressedBuffer, static_cast<size_t>(UncompressedSize), CompressedBuffer,
						InputSize, Dictionary ? Dictionary->DecompressionDictionary : nullptr);
					ZSTD_freeDCtx(Context);
				}
			}
		};

		if (!bIsOneFrame)
		{
			UE_LOGF(LogZstd, Warning, "Zstd can't decompress 0x%llx bytes that are not one zstd frame", CompressedSize);
			return false;
		}
		if (!bFoundDictionary)
		{
			UE_LOGF(LogZstd, Warning, "Zstd can't decompress data that needs dictionary %u, which is not registered", DictionaryId);
			return false;
		}
		if (ZSTD_isError(Result))
		{
			UE_LOGF(LogZstd, Warning, "Zstd failed to decompress 0x%llx bytes: %hs", CompressedSize, ZSTD_getErrorName(Result));
			return false;
		}
		if (Result != static_cast<size_t>(UncompressedSize))
		{
			UE_LOGF(LogZstd, Warning, "Zstd decompressed 0x%llx bytes, expected 0x%llx", static_cast<uint64>(Result), UncompressedSize);
			return false;
		}
		return true;
	}
}

namespace UE::Compression::Zstd
{
	FRegisteredDictionary::~FRegisteredDictionary()
	{
		Private::Zstd::GetDictionaryRegistry().RemoveExpired(Id);
		ZSTD_freeDDict(DecompressionDictionary);
		for (const TPair<int32, ZSTD_CDict*>& Prepared : CompressionDictionaries)
		{
			ZSTD_freeCDict(Prepared.Value);
		}
	}

	TSharedPtr<const FRegisteredDictionary> RegisterDictionary(TConstArrayView<uint8> Dictionary)
	{
		TSharedPtr<FRegisteredDictionary> Registered;
		UE_AUTORTFM_OPEN
		{
			Registered = Private::Zstd::GetDictionaryRegistry().Register(Dictionary);
		};
		// Copy it outside the open block, so that a transaction that aborts releases the registration.
		const TSharedPtr<const FRegisteredDictionary> Registration = Registered;
		UE_AUTORTFM_OPEN
		{
			Registered.Reset();
		};
		return Registration;
	}

	uint32 GetDictionaryId(const TSharedPtr<const FRegisteredDictionary>& Dictionary)
	{
		return Dictionary ? Dictionary->Id : 0;
	}

	bool IsDictionaryRegistered(uint32 Id)
	{
		bool bRegistered = false;
		UE_AUTORTFM_OPEN
		{
			bRegistered = Private::Zstd::GetDictionaryRegistry().Contains(Id);
		};
		return bRegistered;
	}

#if WITH_ZSTD_DICTIONARY_TRAINING
	TArray<uint8> TrainDictionary(TConstArrayView<TConstArrayView<uint8>> Samples, int32 MaxSize, uint32 Id)
	{
		if (MaxSize <= 0 || (Id != 0 && !IsValidDictionaryId(Id)))
		{
			UE_LOGF(LogZstd, Error, "Zstd can't train a dictionary of %d bytes with ID %u", MaxSize, Id);
			return {};
		}

		// zstd's trainer counts the sequences of this length in each sample, and shorter samples have none. The trainer reads out of bounds
		// when the leading three quarters of the samples, which it trains on, total fewer bytes than this.
		constexpr int32 DmerSize = 8;

		// zstd takes the samples back to back, with their sizes.
		int64 TotalSize = 0;
		for (TConstArrayView<uint8> Sample : Samples)
		{
			TotalSize += Sample.Num() >= DmerSize ? Sample.Num() : 0;
		}
		if (TotalSize >= MAX_uint32)
		{
			UE_LOGF(LogZstd, Error, "Zstd can't train a dictionary on %lld bytes of samples: its trainer takes less than 4 GiB", TotalSize);
			return {};
		}
		TArray64<uint8> Concatenated;
		Concatenated.Reserve(TotalSize);
		TArray<size_t> SampleSizes;
		SampleSizes.Reserve(Samples.Num());
		for (TConstArrayView<uint8> Sample : Samples)
		{
			if (Sample.Num() >= DmerSize)
			{
				Concatenated.Append(Sample.GetData(), Sample.Num());
				SampleSizes.Add(Sample.Num());
			}
		}

		TArray<uint8> Dictionary;
		Dictionary.SetNumUninitialized(MaxSize);
		size_t Size = 0;
		UE_AUTORTFM_OPEN
		{
			// zstd's trainer keeps settings in statics.
			static UE::FMutex TrainingMutex;
			UE::TUniqueLock Lock(TrainingMutex);

			// The parameters ZDICT_trainFromBuffer() uses, plus the ID. zstd derives the ID from the content when it is 0.
			ZDICT_fastCover_params_t Params = {};
			Params.d = DmerSize;
			Params.steps = 4;
			Params.zParams.compressionLevel = ZSTD_CLEVEL_DEFAULT;
			Params.zParams.dictID = Id;
			Size = ZDICT_optimizeTrainFromBuffer_fastCover(Dictionary.GetData(), Dictionary.Num(), Concatenated.GetData(), SampleSizes.GetData(),
				static_cast<unsigned>(SampleSizes.Num()), &Params);
		};
		if (ZDICT_isError(Size))
		{
			UE_LOGF(LogZstd, Error, "Zstd failed to train a dictionary on %d samples of at least %d bytes: %hs", SampleSizes.Num(), DmerSize,
				ZDICT_getErrorName(Size));
			return {};
		}
		Dictionary.SetNum(IntCastChecked<int32>(Size));
		return Dictionary;
	}
#endif // WITH_ZSTD_DICTIONARY_TRAINING
}
