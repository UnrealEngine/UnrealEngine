// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/** The following just contains some utils that is common in UI code. Tools can opt for their own description but using this helps with consistency. */
namespace UE::TweeningUtilsEditor
{
struct FKeyBlendInfo;
	
/** Util enum which is useful for UI code to abstract functions.*/
enum class EBlendFunction : uint8
{
	ControlsToTween,
	PushPull,
	BlendNeighbor,
	BlendRelative,
	BlendEase,
	SmoothRough,

	// Add new entries above.
	Num
};

TWEENINGUTILSEDITOR_API double EvaluateBlend(EBlendFunction InFunction, const FKeyBlendInfo& InBlendInfo);
}