// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "KeyBlendInfo.h"

namespace UE::TweeningUtilsEditor
{
TWEENINGUTILSEDITOR_API double Blend_ControlsToTween(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILSEDITOR_API double Blend_PushPull(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILSEDITOR_API double Blend_Neighbor(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILSEDITOR_API double Blend_Relative(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILSEDITOR_API double Blend_Ease(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILSEDITOR_API double Blend_SmoothRough(const FKeyBlendInfo& InBlendInfo);
}
