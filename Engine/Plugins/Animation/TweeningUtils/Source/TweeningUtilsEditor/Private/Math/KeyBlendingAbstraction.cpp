// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/KeyBlendingAbstraction.h"

#include "Math/KeyBlendInfo.h"
#include "Math/KeyBlendingFunctions.h"

namespace UE::TweeningUtilsEditor
{
double EvaluateBlend(EBlendFunction InFunction, const FKeyBlendInfo& InBlendInfo)
{
	static_assert(static_cast<int32>(EBlendFunction::Num) == 6, "Extend this switch");
	switch (InFunction)
	{
	case EBlendFunction::ControlsToTween: return Blend_ControlsToTween(InBlendInfo);
	case EBlendFunction::PushPull: return Blend_PushPull(InBlendInfo);
	case EBlendFunction::BlendNeighbor: return Blend_Neighbor(InBlendInfo);
	case EBlendFunction::BlendRelative: return Blend_Relative(InBlendInfo);
	case EBlendFunction::BlendEase: return Blend_Ease(InBlendInfo);
	case EBlendFunction::SmoothRough: return Blend_SmoothRough(InBlendInfo);
	default: checkNoEntry(); return InBlendInfo.CurrentValue;
	}
}
}


