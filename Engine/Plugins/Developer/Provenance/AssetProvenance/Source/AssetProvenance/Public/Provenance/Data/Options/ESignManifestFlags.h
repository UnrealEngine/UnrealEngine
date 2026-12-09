// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::AssetProvenance
{
/** Actions to perform when signing a manifest. */
enum class ESignManifestFlags : uint8
{
	None = 0,

	/**
	 * What should happen to the history:
	 * - RollForward: the history rolls forward to the next manifest when the IPendingRollForward the signing call returns is applied or
	 *   destroyed. Edits are then recorded to a new working manifest. Signing reads the signed result back to capture it as the next
	 *   version's parent, which costs about as much again as signing.
	 * - No RollForward: the history remains in the working manifest. Use when you only want to generate a signed manifest but want to continue
	 * editing the working manifest after. 
	 */
	RollForward = 1 << 0,

	/** Records in the signed manifest that the content was converted into the signed file's format. */
	AddConvertedAction = 1 << 1
};
ENUM_CLASS_FLAGS(ESignManifestFlags)
}
