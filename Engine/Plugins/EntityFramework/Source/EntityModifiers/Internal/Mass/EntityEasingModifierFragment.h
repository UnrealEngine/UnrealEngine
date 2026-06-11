// Copyright Epic Games, Inc. All Rights Reserved.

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

	FEntityEasingModifierFragment() = default;
	UE_API explicit FEntityEasingModifierFragment(TNonNullPtr<verse::easing_modifier> InModifier);

	double EaseInStart = 0.0;
	double EaseInEnd = 0.0;
	float CurrentInParameter = 0.0f;
	float CurrentOutParameter = 0.0f;
	float EaseOutOffset = 0.0f;
	float EaseOutDuration = 0.0f;
};

template<>
struct TMassFragmentTraits<FEntityEasingModifierFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

#undef UE_API