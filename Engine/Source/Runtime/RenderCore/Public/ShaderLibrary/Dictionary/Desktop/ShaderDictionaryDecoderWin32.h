// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderLibrary/Dictionary/ShaderDictionaryDecoderGeneric.h"

#if PLATFORM_WINDOWS

class FShaderDictionaryDecoderWin32 : public FShaderDictionaryDecoderGeneric
{
public:
	~FShaderDictionaryDecoderWin32();

	void Initialize(TConstArrayView<uint8> InDictionary, int32 SlotCount);

	bool Decompress(uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize);

private:
	struct FMappedSlot
	{
		/** Guards the output */
		FCriticalSection Lock;

		/** Reserved range with the shared dictionary pages in front */
		uint8* Base = nullptr;

		/** Output bytes committed behind the dictionary */
		int64 Committed = 0;
	};

	bool CreateMappedSlot(FMappedSlot& Slot);

	void ReleaseMapping();

	/** Shareable pages holding the dictionary once, null without the mapping */
	void* Section = nullptr;

	/** Group dictionary bytes */
	int64 DictionaryBytes = 0;

	/** Decode buffers with the shared dictionary pages in front */
	TArray<TUniquePtr<FMappedSlot>> MappedSlots;
};

using FShaderDictionaryDecoder = FShaderDictionaryDecoderWin32;

#endif // PLATFORM_WINDOWS
