// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationValidationTestHelpers.h"
#include "BlendSpaceTestFixtures.h"
#include "Containers/Array.h"

/** The blend space rule cases over the family-agnostic helpers (AnimationValidationTestHelpers.h). */
namespace UE::AnimationValidation::Tests::BlendSpace
{
	using FRuleCase = TRuleCase<FFixture>;
	const TArray<FRuleCase>& GetRuleCases();
}
