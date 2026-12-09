// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityEasingModifierFragment.h"
#include "EntityEasingModifier.h"
#include "EntityEasingWindow.h"
#include "Verse.h"

const FLazyName FEntityEasingModifierFragment::EaseInEvent("EaseInEvent");
const FLazyName FEntityEasingModifierFragment::PostEaseInEvent("PostEaseInEvent");
const FLazyName FEntityEasingModifierFragment::EaseOutEvent("EaseOutEvent");
const FLazyName FEntityEasingModifierFragment::PostEaseOutEvent("PostEaseOutEvent");

FEntityEasingModifierFragment::FEntityEasingModifierFragment(TNonNullPtr<verse::easing_modifier> InModifier)
{
	check(IsInGameThread());

	if (InModifier->bIsEaseInActive)
	{
		EaseInStart = InModifier->EaseInStartTime + InModifier->ClientData.SampledEaseInOffset;
		EaseInEnd = InModifier->EaseInStartTime + InModifier->ClientData.SampledEaseInOffset + InModifier->ClientData.SampledEaseInDuration;
	}
	else
	{
		EaseInStart = std::numeric_limits<double>::infinity();
		EaseInEnd = std::numeric_limits<double>::infinity();
	}

	if (InModifier->bIsEaseOutActive)
	{
		EaseOutStart = InModifier->EaseOutStartTime + InModifier->ClientData.SampledEaseOutOffset;
		EaseOutEnd = InModifier->EaseOutStartTime + InModifier->ClientData.SampledEaseOutOffset + InModifier->ClientData.SampledEaseOutDuration;
	}
	else
	{
		EaseOutStart = std::numeric_limits<double>::infinity();
		EaseOutEnd = std::numeric_limits<double>::infinity();
	}
}
