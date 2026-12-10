// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationTestFixtures.h"
#include "TestHandles/AnimSequenceTestHandle.h"
#include "TestHandles/SkeletonTestHandle.h"

class UObject;
class UPackage;
class USkeleton;

namespace UE::AnimationValidation::Tests
{
	/**
	 * Cooked animation content as an editor build loads it, without cooked content on disk: the objects sit in a package flagged the way the linker flags a package cooked for the editor.
	 * Any fixture can hold such an object next to its editable ones: AddCookedSequence adopts the cooked package, so the fixture releases it with everything else.
	 */
	namespace CookedAnimation
	{
		// A package under the fixtures' /Temp root with the flags the linker sets on cooked content an editor build loads
		ANIMATIONVALIDATIONTESTS_API UPackage* MakeCookedPackage();

		// A sequence on the skeleton in a cooked package of its own, held by the fixture; the constructor sees the cooked package, so the sequence has no data model
		ANIMATIONVALIDATIONTESTS_API FAnimSequenceHandle AddCookedSequence(FFixtureBase& Fixture, USkeleton& Skeleton);

		/** The asset under test: a cooked sequence on a one-bone skeleton the fixture owns, so a test may change the skeleton under it. */
		struct ANIMATIONVALIDATIONTESTS_API FFixture : public FFixtureBase
		{
			FFixture();

			FSkeletonHandle Skeleton;
			FAnimSequenceHandle Sequence;

		protected:
			virtual UObject* GetAssetObject() override;
		};
	}
}
