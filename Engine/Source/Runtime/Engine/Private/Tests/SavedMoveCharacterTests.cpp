// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSavedMoveCharacterMaxDeltaTest, "System.Engine.Networking.CharacterMovement.SavedMoveMaxDelta", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSavedMoveCharacterMaxDeltaTest::RunTest(const FString& Parameters)
{
	const FSavedMovePtr PendingMove = MakeShared<FSavedMove_Character>();
	const FSavedMovePtr NewMove = MakeShared<FSavedMove_Character>();
	PendingMove->Clear();
	NewMove->Clear();

	// A character can still be moving after input is released.
	PendingMove->StartVelocity = NewMove->StartVelocity = FVector(100.0, 0.0, 0.0);
	PendingMove->MaxSpeed = NewMove->MaxSpeed = 600.0f;

	// Use exactly representable deltas to exercise the boundary.
	constexpr float Step = 1.0f / 128.0f;
	constexpr float MaxDelta = 16.0f * Step;
	PendingMove->DeltaTime = Step;
	auto CanCombine = [&](float NewDelta)
	{
		NewMove->DeltaTime = NewDelta;
		return PendingMove->CanCombineWith(NewMove, nullptr, MaxDelta);
	};

	TestTrue(TEXT("Coasting below the limit"), CanCombine(14.0f * Step));
	TestFalse(TEXT("Coasting at the limit"), CanCombine(15.0f * Step));
	TestFalse(TEXT("Coasting above the limit"), CanCombine(16.0f * Step));

	PendingMove->Acceleration = NewMove->Acceleration = FVector::ForwardVector;
	PendingMove->AccelNormal = NewMove->AccelNormal = FVector::ForwardVector;
	TestTrue(TEXT("Accelerating below the limit"), CanCombine(14.0f * Step));
	TestFalse(TEXT("Accelerating at the limit"), CanCombine(15.0f * Step));
	TestFalse(TEXT("Accelerating above the limit"), CanCombine(16.0f * Step));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
