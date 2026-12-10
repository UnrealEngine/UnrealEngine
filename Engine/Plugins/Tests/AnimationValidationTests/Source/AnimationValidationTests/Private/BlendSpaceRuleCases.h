// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
