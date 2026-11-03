// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::AssetProvenance
{
/**
 * What to add to a manifest signed into the file the asset's provenance data itself lives in.
 */
enum class ESignAndEmbedCustomFlags : uint8
{
	None = 0,

	/** Records in the signed manifest that the content was converted into the host's format. */
	AddConvertedAction = 1 << 0
};
ENUM_CLASS_FLAGS(ESignAndEmbedCustomFlags)
}
