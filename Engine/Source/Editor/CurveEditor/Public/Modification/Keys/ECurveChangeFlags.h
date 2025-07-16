// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::CurveEditor
{
/** Flags about the types of changes that can be made to a curve. */
enum class ECurveChangeFlags : uint8
{
	None,

	/** Detect change of FKeyPosition for FKeyHandles that are present before and after the change. */
	MoveKeys = 1 << 0,
	/** Detect FKeyHandles that are present after the change, but were not present before the change. */
	AddKeys = 1 << 1,
	/** Detect FKeyHandles that are not present after the change, but were present before the change. */
	RemoveKeys = 1 << 2,
	/**
	 * Detect FKeyAttributes that are different after the change.
	 * The attribute changes are detected for FKeyHandles that are present before and after the change.
	 */
	KeyAttributes = 1 << 3,
	/** Detect changes to the curve attributes, e.g. pre and post extrapolation, etc. */
	CurveAttributes = 1 << 4,

	KeyData = MoveKeys | AddKeys | RemoveKeys | KeyAttributes,
	All = KeyData | CurveAttributes
};
ENUM_CLASS_FLAGS(ECurveChangeFlags);
}
