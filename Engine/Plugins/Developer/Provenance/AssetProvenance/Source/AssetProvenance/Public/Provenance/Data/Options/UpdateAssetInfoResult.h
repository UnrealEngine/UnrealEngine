// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenance
{
/** What IManifestBuilder::UpdateUnrealAssetInfo did with the value it was handed. */
enum class EUpdateAssetInfoResult : uint8
{
	/** The call failed. The reason is already logged. */
	Failed,

	/** The value matched what was already recorded, so nothing changed. */
	NoChange,

	/** The value differed from what was recorded, and the new value replaced it. */
	Recorded,

	Count
};
}
