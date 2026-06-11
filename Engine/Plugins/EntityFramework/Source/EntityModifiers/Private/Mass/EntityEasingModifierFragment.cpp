// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityEasingModifierFragment.h"
#include "EntityEasingModifier.h"
#include "EntityEasingWindow.h"
#include "Verse.Verse.gen.h"

FEntityEasingModifierFragment::FEntityEasingModifierFragment(TNonNullPtr<verse::easing_modifier> InModifier)
{
	check(IsInGameThread());

	const double StartTime = verse::Verse::GetSecondsSinceEpoch();
	EaseInStart = StartTime + InModifier->SampledEaseInOffset;
	EaseInEnd = StartTime + InModifier->SampledEaseInOffset + InModifier->SampledEaseInDuration;

	if (InModifier->EaseOutRequest.bRequested && InModifier->EaseOutRequest.bReplaceEaseOut)
	{
		EaseOutOffset = InModifier->EaseOutRequest.Offset;
		EaseOutDuration = InModifier->EaseOutRequest.Duration;
	}
	else
	{
		EaseOutOffset = static_cast<float>(InModifier->SampledEaseOutOffset);
		EaseOutDuration = static_cast<float>(InModifier->SampledEaseOutDuration);
	}
}
