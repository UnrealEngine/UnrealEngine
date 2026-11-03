// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::AssetProvenance
{
enum class EUpdateAssetInfoFlags : uint8
{
	None = 0,

	/**
	 * Records an action when the asset is not at the path the manifest already had, so that the change becomes part of
	 * the asset's history rather than only overwriting what was there.
	 */
	TrackPathChangeAsAction = 1 << 0,

	Default = TrackPathChangeAsAction
};
ENUM_CLASS_FLAGS(EUpdateAssetInfoFlags)
}
