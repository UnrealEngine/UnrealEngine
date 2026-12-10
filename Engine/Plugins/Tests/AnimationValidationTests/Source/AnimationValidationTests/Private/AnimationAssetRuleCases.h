// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationTestFixtures.h"
#include "AnimationValidationTestHelpers.h"
#include "Containers/Array.h"

namespace UE::AnimationValidation::Tests::AnimationAsset
{
	/** The AnimationAsset catalogue's cases; each runs on top of the family's valid asset. */
	const TArray<TRuleCase<FFixtureBase>>& GetRuleCases();
}
