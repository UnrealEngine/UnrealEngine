// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationValidationTestFixtures.h"
#include "AnimationValidationTestHelpers.h"
#include "Containers/Array.h"

namespace UE::AnimationValidation::Tests::AnimationAsset
{
	/** The AnimationAsset catalogue's cases; each runs on top of the family's valid asset. */
	const TArray<TRuleCase<FFixtureBase>>& GetRuleCases();
}
