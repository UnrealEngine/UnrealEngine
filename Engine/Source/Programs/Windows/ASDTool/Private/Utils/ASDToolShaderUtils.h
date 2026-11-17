// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FShaderCodeEntry;

namespace ASDTool
{

/** Decompress one archive entry and return views into the retained full blob. */
void DecompressAndExtract(
	const FShaderCodeEntry& Entry,
	const uint8* CompressedPtr,
	TArray<uint8>& UncompressedBuffer,
	TArrayView64<const uint8>& OutShaderCode,
	TArrayView64<const uint8>& OutSRTData);

} // namespace ASDTool
