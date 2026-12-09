// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "Animation/AnimSequence.h"
#include "AnimationBlueprintLibrary.h"
#include "CQTest.h"
#include "UObject/Package.h"

TEST_CLASS(FUAFAnimationBlueprintLibraryBonePoseTests, "Animation.UAF.AnimationBlueprintLibrary.BonePose")
{
	// A sequence without a skeleton makes the library return no poses; the single bone queries must return identity instead of reading past the empty result.
	TEST_METHOD(GetBonePoseForTime_SequenceWithoutSkeleton_ReturnsIdentity)
	{
		UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage());
		ASSERT_THAT(IsNotNull(Sequence));
		ASSERT_THAT(IsNull(Sequence->GetSkeleton()));
		TestRunner->AddExpectedMessagePlain(TEXT("Invalid Animation Sequence supplied for GetBonePosesForTime"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		FTransform Pose(FQuat::Identity, FVector(1.0, 2.0, 3.0));
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UAnimationBlueprintLibrary::GetBonePoseForTime(Sequence, FName("root"), 0.0f, false, Pose);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ASSERT_THAT(IsTrue(Pose.Equals(FTransform::Identity)));
	}

	TEST_METHOD(GetBonePoseForFrame_SequenceWithoutSkeleton_ReturnsIdentity)
	{
		UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage());
		ASSERT_THAT(IsNotNull(Sequence));
		ASSERT_THAT(IsNull(Sequence->GetSkeleton()));
		TestRunner->AddExpectedMessagePlain(TEXT("Invalid Animation Sequence supplied for GetBonePosesForTime"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		FTransform Pose(FQuat::Identity, FVector(1.0, 2.0, 3.0));
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UAnimationBlueprintLibrary::GetBonePoseForFrame(Sequence, FName("root"), 0, false, Pose);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ASSERT_THAT(IsTrue(Pose.Equals(FTransform::Identity)));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
