// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"
#include "EditorViewportEnums.generated.h"

/**
 * Units used by measuring tool
 */
UENUM()
enum EMeasuringToolUnits : int
{
	MeasureUnits_Centimeters UMETA(DisplayName="Centimeters"),
	MeasureUnits_Meters      UMETA(DisplayName="Meters"),
	MeasureUnits_Kilometers  UMETA(DisplayName="Kilometers")
};

UENUM()
enum class EMarqueeSelectionMode : uint8
{
	/** Selects anything the marquee touches. */
	Crossing,
	/** Selects only items the marquee surrounds. */
	Window,
	/** When dragging to the left, select anything the marquee touches. To the right, only select items the marquee surrounds. */
	CrossLeft,
	/** When dragging to the right, select anything the marquee touches. To the left, only select items the marquee surrounds. */
	CrossRight
};
