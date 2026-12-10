// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

/**
 * Dictionaries for NAME_Zstd. A dictionary primes zstd with data typical of the input, which mostly helps small inputs.
 * To compress with one, pass its ID to FCompression as the CompressionData of NAME_Zstd. zstd stores the ID in the compressed data, and
 * decompression looks the dictionary up by it, so data compressed with a dictionary can be read only while that dictionary is registered.
 */
namespace UE::Compression::Zstd
{
	/** Lowest dictionary ID; zstd reserves the IDs below it. */
	inline constexpr uint32 FirstDictionaryId = 0x8000;

	/** Highest dictionary ID; zstd reserves the IDs above it. */
	inline constexpr uint32 LastDictionaryId = 0x7FFFFFFF;

	/** Returns whether a dictionary may have the ID. */
	[[nodiscard]] constexpr bool IsValidDictionaryId(uint64 Id)
	{
		return Id >= FirstDictionaryId && Id <= LastDictionaryId;
	}

	/** A registered dictionary. It stays registered while a shared pointer to it exists. */
	struct FRegisteredDictionary;

	/**
	 * Registers a copy of a dictionary in zstd's dictionary format, which TrainDictionary() and the zstd tools write, and prepares the copy
	 * for zstd. Dictionary only needs to be valid during the call. Returns the registered dictionary when the same bytes are already
	 * registered.
	 * The dictionary stays registered until the last shared pointer to it is destroyed and the calls that are using it have finished.
	 * Returns null if the data is not a valid dictionary, IsValidDictionaryId() is false for its ID, or other bytes are registered under
	 * the ID.
	 * Thread-safe.
	 */
	[[nodiscard]] CORE_API TSharedPtr<const FRegisteredDictionary> RegisterDictionary(TConstArrayView<uint8> Dictionary);

	/** Returns the dictionary's ID, which FCompression takes as the CompressionData of NAME_Zstd, or 0 for a null pointer. */
	[[nodiscard]] CORE_API uint32 GetDictionaryId(const TSharedPtr<const FRegisteredDictionary>& Dictionary);

	/** Not callable with a temporary pointer, which may be the only thing that keeps the dictionary registered. */
	uint32 GetDictionaryId(TSharedPtr<const FRegisteredDictionary>&&) = delete;

	/** Returns whether a dictionary with the ID is registered. Thread-safe. */
	[[nodiscard]] CORE_API bool IsDictionaryRegistered(uint32 Id);

#if WITH_ZSTD_DICTIONARY_TRAINING
	/**
	 * Trains a dictionary of at most MaxSize bytes on samples of the data it is for. The dictionary gets the ID, for which
	 * IsValidDictionaryId() must be true, or with an ID of 0, one that zstd derives from the dictionary's content.
	 * Skips samples shorter than 8 bytes. Returns an empty array if training fails, for example on too few samples.
	 * A dictionary that replaces another needs a new ID, since data compressed with the old one names its ID.
	 * Thread-safe: one thread trains at a time.
	 */
	[[nodiscard]] CORE_API TArray<uint8> TrainDictionary(TConstArrayView<TConstArrayView<uint8>> Samples, int32 MaxSize, uint32 Id = 0);
#endif
}
