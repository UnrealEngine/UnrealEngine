// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"
#include "UObject/ObjectMacros.h"

#include "DebugTypes.generated.h"

/**
 * Options that make the data storage collect information for debugging. Each option stays enabled until it's been disabled as
 * many times as it was enabled, so several tools can depend on the same option.
 */
UENUM(meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EEditorDataStorageDebugOptions : uint32
{
	None = 0 UMETA(Hidden),
	/** Mirrors information about every registered table into rows, so tables can be inspected through the data storage itself. */
	TableMirror = 1 << 0,
	/** Tracks how much memory the data storage uses, for the parts of the data storage that report it. */
	MemoryTracking = 1 << 1,
};
ENUM_CLASS_FLAGS(EEditorDataStorageDebugOptions);

namespace UE::Editor::DataStorage
{
	using EDebugOptions = EEditorDataStorageDebugOptions;
} // namespace UE::Editor::DataStorage
