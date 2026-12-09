// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::AssetProvenance
{
/** Flags for starting provenance data from a content file. */
enum class EImportFlags : uint8
{
	None = 0,

	/**
	 * Records no format change. The caller records it instead, with the action that describes it best.
	 * @see IManifestBuilder::AddConvertedAction
	 * @see IManifestBuilder::AddTranscodedAction
	 */
	SkipConvertedAction = 1 << 0
};
ENUM_CLASS_FLAGS(EImportFlags)
}
