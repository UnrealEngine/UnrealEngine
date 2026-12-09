// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInterpolateBodyStateTest, "Cadence.Unit.CaptureInterpolation.InterpolateBodyState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceInterpolateBodyStateTest::RunTest(const FString& Parameters)
{
	FCadenceBodyState Start;
	Start.X = FVector(0.0, 10.0, 0.0);
	Start.R = FQuat(FVector::UpVector, 0.0);
	Start.S = FVector(1.0, 1.0, 1.0);
	Start.V = FVector(300.0, 0.0, 0.0);
	Start.W = FVector(0.0, 0.0, 1.0);
	Start.bSleeping = true;

	FCadenceBodyState End;
	End.X = FVector(90.0, 10.0, 30.0);
	End.R = FQuat(FVector::UpVector, UE_HALF_PI);
	End.S = FVector(2.0, 1.0, 1.0);
	End.V = FVector(600.0, 0.0, 0.0);
	End.W = FVector(0.0, 0.0, 3.0);
	End.bSleeping = false;

	const FCadenceBodyState AtStart = UCadenceStateCacheSubsystem::InterpolateBodyState(Start, End, 0.0);
	TestTrue(TEXT("alpha 0 is the start's position"), AtStart.X.Equals(Start.X));
	TestTrue(TEXT("alpha 0 is the start's rotation"), AtStart.R.Equals(Start.R));
	TestTrue(TEXT("alpha 0 is the start's velocity"), AtStart.V.Equals(Start.V));

	const FCadenceBodyState AtEnd = UCadenceStateCacheSubsystem::InterpolateBodyState(Start, End, 1.0);
	TestTrue(TEXT("alpha 1 is the end's position"), AtEnd.X.Equals(End.X));
	TestTrue(TEXT("alpha 1 is the end's rotation"), AtEnd.R.Equals(End.R, 1.0e-6));
	TestTrue(TEXT("alpha 1 is the end's scale"), AtEnd.S.Equals(End.S));
	TestTrue(TEXT("alpha 1 is the end's angular velocity"), AtEnd.W.Equals(End.W));

	const FCadenceBodyState Third = UCadenceStateCacheSubsystem::InterpolateBodyState(Start, End, 1.0 / 3.0);
	TestTrue(TEXT("a third of the way in position"), Third.X.Equals(FVector(30.0, 10.0, 10.0), 1.0e-6));
	TestTrue(TEXT("a third of the way in velocity"), Third.V.Equals(FVector(400.0, 0.0, 0.0), 1.0e-6));
	TestTrue(TEXT("a third of the way in scale"), Third.S.Equals(FVector(4.0 / 3.0, 1.0, 1.0), 1.0e-6));
	TestTrue(TEXT("a third of the quarter turn"), Third.R.Equals(FQuat(FVector::UpVector, UE_HALF_PI / 3.0), 1.0e-6));
	TestTrue(TEXT("the sleeping flag is the start's"), Third.bSleeping);

	/** Rotation takes the short arc: from 170 to -170 degrees about up is 20 degrees through 180, not 340 the other way. */
	FCadenceBodyState TurnStart;
	TurnStart.R = FQuat(FVector::UpVector, FMath::DegreesToRadians(170.0));
	FCadenceBodyState TurnEnd;
	TurnEnd.R = FQuat(FVector::UpVector, FMath::DegreesToRadians(-170.0));
	const FCadenceBodyState TurnHalf = UCadenceStateCacheSubsystem::InterpolateBodyState(TurnStart, TurnEnd, 0.5);
	TestTrue(TEXT("the midpoint of the short arc faces 180 degrees"), FMath::IsNearlyEqual(FMath::Abs(TurnHalf.R.Rotator().Yaw), 180.0, 1.0e-3));

	const FCadenceBodyState Below = UCadenceStateCacheSubsystem::InterpolateBodyState(Start, End, -2.0);
	const FCadenceBodyState Above = UCadenceStateCacheSubsystem::InterpolateBodyState(Start, End, 5.0);
	TestTrue(TEXT("an alpha below 0 is the start"), Below.X.Equals(Start.X));
	TestTrue(TEXT("an alpha above 1 is the end"), Above.X.Equals(End.X));
	return true;
}

#endif
