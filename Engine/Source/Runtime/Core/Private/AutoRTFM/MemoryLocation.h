// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "TaggedPtr.h"

namespace AutoRTFM
{
	struct FMemoryLocationTag
	{
		// Number of bits to use for the Size field.
		static constexpr int SizeBits = 14;
		// Maximum value that can be stored in Size.
		static constexpr uint16 MaxSize = (1u << SizeBits) - 1;

		// Size of the write.
		uint16 Size : SizeBits;
		// If set, then the FMemoryLocation's pointer holds the original data.
		uint16 bIsSmall : 1;
		// If set, then the write shouldn't be considered by the memory validator.
		uint16 bNoMemoryValidation : 1;
	};
	static_assert(sizeof(FMemoryLocationTag) == 2);
	
	using FMemoryLocation = TTaggedPtr<void, FMemoryLocationTag>;
}
