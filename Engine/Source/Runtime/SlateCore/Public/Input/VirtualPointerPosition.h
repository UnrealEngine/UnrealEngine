// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Math/Vector2D.h"
#include "Types/SlateVector2.h"

/**
 * Represents the current and last cursor position in a "virtual window" for events that are routed to widgets transformed in a 3D scene.
 */
struct FVirtualPointerPosition
{
	FVirtualPointerPosition()
		: CurrentCursorPosition(FVector2f::ZeroVector)
		, LastCursorPosition(FVector2f::ZeroVector)
	{}

	FVirtualPointerPosition(const FVector2f& InCurrentCursorPosition, const FVector2f& InLastCursorPosition)
		: CurrentCursorPosition(InCurrentCursorPosition)
		, LastCursorPosition(InLastCursorPosition)
	{}

	FVector2f CurrentCursorPosition;
	FVector2f LastCursorPosition;
};
