// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "KeyBlendInfo.h"

namespace UE::TweeningUtils
{
TWEENINGUTILS_API double Blend_ControlsToTween(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILS_API double Blend_PushPull(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILS_API double Blend_Neighbor(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILS_API double Blend_Relative(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILS_API double Blend_Ease(const FKeyBlendInfo& InBlendInfo);

TWEENINGUTILS_API double Blend_SmoothRough(const FKeyBlendInfo& InBlendInfo);
}
