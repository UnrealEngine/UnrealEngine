// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::CurveEditorTools
{
/** Describes how keys are supposed to be snapped when using the lattice tool. */
enum class EAxisSnapMode : uint8
{
	/** Mouse is unlocked, i.e can move freely in 2D space. */
	Unrestricted,
	
	/** Do not snap the keys in X direction. E.g. when user has shift pressed and is moving up / down (in y direction). */
	IgnoreSnapOnX,
	/** Do not snap the keys in Y direction. E.g. when user has shift pressed and is moving left / right (in x direction). */
	IgnoreSnapOnY,

	IgnoreSnapping = IgnoreSnapOnY | IgnoreSnapOnX
};
ENUM_CLASS_FLAGS(EAxisSnapMode);
}