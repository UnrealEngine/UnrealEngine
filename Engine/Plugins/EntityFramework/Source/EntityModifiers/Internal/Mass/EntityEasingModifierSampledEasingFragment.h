// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "VerseModifier.h"
#include "EntitySampledEasingModifierNative.h"
#include "EntityEasingModifier.h"
#include "EntityEasingModifierSampledEasingFragment.generated.h"

/** Fragment holding Verse easing objects values for an easing_modifier */
USTRUCT()
struct FEntityEasingModifierSampledEasingFragment : public FMassFragment
{
	GENERATED_BODY()

	FEntityEasingModifierSampledEasingFragment() = default;
	explicit FEntityEasingModifierSampledEasingFragment(TNonNullPtr<verse::easing_modifier> InModifier)
		: EaseIn(InModifier->ClientData.SampledEaseIn)
		, EaseOut(InModifier->ClientData.SampledEaseOut)
	{}

	FEntitySampledEasingModifierNative EaseIn;
	FEntitySampledEasingModifierNative EaseOut;
	float Result = 0.0f;
};
