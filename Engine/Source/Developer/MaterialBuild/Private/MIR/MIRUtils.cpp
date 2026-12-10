// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MIR/MIRUtils.h"

#if WITH_EDITOR

namespace MIR
{

uint32 HashBytes(const void* InPtr, uint32 Size)
{
	if (!ensure((uintptr_t)InPtr % 4 == 0))
	{
		check(false);
		return 0;
	}

	uint32 Hash = 0;

	// Fold each word with the cheap mixing step, and avalanche once at the end.
	const uint32* WordPtr = (const uint32*)InPtr;
	uint32 NumWords = Size / 4;
	for (uint32 i = 0; i < NumWords; ++i)
	{
		Hash = HashMixStep(Hash, WordPtr[i]);
	}

	const uint8* EndPtr = (const uint8*)(WordPtr + NumWords);

	uint32 End = 0;
	switch (Size % 4)
	{
		case 3: End |= uint32(EndPtr[2]) << 16; // fallthrough
		case 2: End |= uint32(EndPtr[1]) << 8;  // fallthrough
		case 1: End |= uint32(EndPtr[0]);        // fallthrough
			Hash = HashMixStep(Hash, End);
		default: break;
	}

	return HashMixFinalize(Hash);
}

} // namespace MIR

#endif // #if WITH_EDITOR
