// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FShaderDictionaryDecoderGeneric
{
public:
	void Initialize(TConstArrayView<uint8> InDictionary, int32 SlotCount);

	bool Decompress(uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize);

protected:
	struct FSlot
	{
		/** Guards the buffer */
		FCriticalSection Lock;

		/** Dictionary followed by the decode output */
		TArray64<uint8> Buffer;
	};

	/** Decodes behind the dictionary at Base, the output starts DictionaryBytes in */
	static bool DecodeBehindDictionary(uint8* Base, int64 DictionaryBytes, int64 OutSize, const uint8* Compressed, int64 CompressedSize);

	static bool DecompressIntoBuffer(const uint8* InDictionary, int64 DictionaryBytes, TArray64<uint8>& Buffer, uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize);

	/** Group dictionary in whole Oodle blocks */
	TArray<uint8> Dictionary;

	/** Decode buffers that keep a copy of the dictionary */
	TArray<TUniquePtr<FSlot>> Slots;
};

#if !PLATFORM_WINDOWS
using FShaderDictionaryDecoder = FShaderDictionaryDecoderGeneric;
#endif // !PLATFORM_WINDOWS
