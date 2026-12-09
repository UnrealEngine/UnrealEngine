// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceInputWeigh.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

/** CadenceWeighInputOverSpan: a level's time-weighted mean over a frame, a cumulative action's sum. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputWeighOverSpanTest, "Cadence.Input.WeighOverSpan",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputWeighOverSpanTest::RunTest(const FString& Parameters)
{
	const FVector Held(1.0, 0.0, 0.0);
	const FCadenceInputLevelChange Release[] = { { 10.5, FVector::ZeroVector } };
	TestEqual(TEXT("a release halfway through the frame weighs half the level"), CadenceWeighInputOverSpan(Held, Release, 10.0, 11.0, false), FVector(0.5, 0.0, 0.0));

	const FCadenceInputLevelChange Two[] = { { 10.5, FVector(1.0, 0.0, 0.0) }, { 10.7, FVector(0.0, 1.0, 0.0) } };
	TestEqual(TEXT("the frame start's level, then each change, weighted by its share"), CadenceWeighInputOverSpan(FVector::ZeroVector, Two, 10.0, 11.0, false), FVector(0.2, 0.3, 0.0));

	const FCadenceInputLevelChange Early[] = { { 9.5, FVector(0.0, 0.0, 1.0) } };
	TestEqual(TEXT("a change from before the frame holds for all of it"), CadenceWeighInputOverSpan(Held, Early, 10.0, 11.0, false), FVector(0.0, 0.0, 1.0));

	TestEqual(TEXT("an empty frame keeps the held level"), CadenceWeighInputOverSpan(Held, {}, 10.0, 11.0, false), Held);
	TestEqual(TEXT("a cumulative action sums its parts"), CadenceWeighInputOverSpan(Held, Two, 10.0, 11.0, true), FVector(1.0, 1.0, 0.0));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
