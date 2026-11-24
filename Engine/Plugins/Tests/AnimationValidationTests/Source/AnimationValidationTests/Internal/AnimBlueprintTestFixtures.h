// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationValidationTestFixtures.h"
#include "TestHandles/AnimBlueprintTestHandle.h"

class UObject;
class USkeleton;

namespace UE::AnimationValidation::Tests::AnimBlueprint
{
	/** The factory-made animation blueprint under test, with the assets its graph uses. */
	struct ANIMATIONVALIDATIONTESTS_API FFixture : public FFixtureBase
	{
		explicit FFixture(USkeleton& Skeleton);

		FAnimBlueprintHandle Blueprint;

	protected:
		virtual UObject* GetAssetObject() override;
	};
}
