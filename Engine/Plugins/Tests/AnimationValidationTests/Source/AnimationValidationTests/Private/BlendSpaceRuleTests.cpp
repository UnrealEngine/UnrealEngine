// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlendSpaceRuleTests.h"

#include "BlendSpaceRuleCases.h"
#include "BlendSpaceTestFixtures.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendSpaceRuleTests)

namespace
{
	using namespace UE::AnimationValidation::Tests;

	const FRuleTestFamily& GetBlendSpaceFamily()
	{
		static const FRuleTestFamily Family = MakeRuleTestFamily<BlendSpace::FFixture>(TEXT("BlendSpace"), BlendSpace::GetRuleCases());
		return Family;
	}
}

IMPLEMENT_ANIMATION_VALIDATION_RULE_TESTS(BlendSpace, GetBlendSpaceFamily)
