// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityEasingModifierFragment.h"
#include "EntityEasingModifier.h"
#include "EntityEasingWindow.h"
#include "Verse.Verse.gen.h"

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
