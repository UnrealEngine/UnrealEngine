// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderLibrary/Dictionary/ShaderDictionaryDecoderGeneric.h"
#include "ShaderCodeLibrary.h"
#include "oodle2.h"

void FShaderDictionaryDecoderGeneric::Initialize(TConstArrayView<uint8> InDictionary, int32 SlotCount)
{
	Dictionary.Append(InDictionary.GetData(), InDictionary.Num());
	for (int32 i = 0; i < SlotCount; i++)
	{
		Slots.Add(MakeUnique<FSlot>());
	}

	UE_LOGF(LogShaderLibrary, Display, "Group dictionary decodes through %d copied slots", Slots.Num());
}

bool FShaderDictionaryDecoderGeneric::Decompress(uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize)
{
	// A free slot already holds the dictionary
	for (const TUniquePtr<FSlot>& Slot : Slots)
	{
		if (Slot->Lock.TryLock())
		{
			const bool bDecoded = DecompressIntoBuffer(Dictionary.GetData(), Dictionary.Num(), Slot->Buffer, Out, OutSize, Compressed, CompressedSize);
			Slot->Lock.Unlock();

			return bDecoded;
		}
	}

	// Every slot busy, a transient buffer pays for the copy
	TArray64<uint8> Transient;

	return DecompressIntoBuffer(Dictionary.GetData(), Dictionary.Num(), Transient, Out, OutSize, Compressed, CompressedSize);
}

bool FShaderDictionaryDecoderGeneric::DecodeBehindDictionary(uint8* Base, int64 DictionaryBytes, int64 OutSize, const uint8* Compressed, int64 CompressedSize)
{
	// Oodle reads the dictionary as the bytes preceding the output, the count it returns includes them
	const OO_SINTa Decoded = OodleLZ_Decompress(
		Compressed, CompressedSize,
		Base + DictionaryBytes, OutSize,
		OodleLZ_FuzzSafe_Yes, OodleLZ_CheckCRC_No, OodleLZ_Verbosity_None,
		Base, DictionaryBytes + OutSize
	);

	return Decoded == DictionaryBytes + OutSize;
}

bool FShaderDictionaryDecoderGeneric::DecompressIntoBuffer(const uint8* InDictionary, int64 DictionaryBytes, TArray64<uint8>& Buffer, uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize)
{
	// The dictionary is copied once, growing keeps it in front
	if (Buffer.IsEmpty())
	{
		Buffer.SetNumUninitialized(DictionaryBytes + OutSize);
		FMemory::Memcpy(Buffer.GetData(), InDictionary, DictionaryBytes);
	}
	else if (Buffer.Num() < DictionaryBytes + OutSize)
	{
		Buffer.SetNumUninitialized(DictionaryBytes + OutSize);
	}

	if (!DecodeBehindDictionary(Buffer.GetData(), DictionaryBytes, OutSize, Compressed, CompressedSize))
	{
		return false;
	}

	FMemory::Memcpy(Out, Buffer.GetData() + DictionaryBytes, OutSize);

	return true;
}
