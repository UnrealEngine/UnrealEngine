// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "EntityEasingModifierFragment.generated.h"

#define UE_API ENTITYMODIFIERS_API

namespace verse
{
class easing_modifier;
}

/** Fragment holding easing values for an easing_modifier */
USTRUCT()
struct FEntityEasingModifierFragment : public FMassFragment
{
	GENERATED_BODY()

	UE_API static const FLazyName EaseInEvent;
	UE_API static const FLazyName PostEaseInEvent;
	UE_API static const FLazyName EaseOutEvent;
	UE_API static const FLazyName PostEaseOutEvent;

	FEntityEasingModifierFragment() = default;
	UE_API explicit FEntityEasingModifierFragment(TNonNullPtr<verse::easing_modifier> InModifier);

	double EaseInStart = 0.0;
	double EaseInEnd = 0.0;
	double EaseOutStart = 0.0f;
	double EaseOutEnd = 0.0f;
	double PreviousTime = 0.0;
	float CurrentInParameter = 0.0f;
	float CurrentOutParameter = 0.0f;
};

#undef UE_API