// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/FInvertiblePiecewiseLinearFunction.h"

// Tests for FInvertiblePiecewiseLinearFunction (Framework/), the curve used by LinkableScrollBar to map scroll offsets.

namespace UE::Slate::Test::InvertiblePiecewiseLinearFunction
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

// FInvertiblePiecewiseLinearFunction left SubFunctions empty when every segment was a duplicate or flat,
// and the lookups then indexed SubFunctions[0].
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvertiblePiecewiseLinearFunctionDegeneratePointsTest, "Slate.Framework.InvertiblePiecewiseLinearFunction.DegeneratePointsFallBackToIdentity", UE::Slate::Test::InvertiblePiecewiseLinearFunction::TestFlags)
bool FSlateInvertiblePiecewiseLinearFunctionDegeneratePointsTest::RunTest(const FString& Parameters)
{
	const FInvertiblePiecewiseLinearFunction Flat(TArray<FVector2f>{ FVector2f(0.f, 0.f), FVector2f(1.f, 0.f) });
	TestEqual(TEXT("All-flat points fall back to the identity (SolveForY)"), Flat.SolveForY(0.5f), 0.5f);
	TestEqual(TEXT("All-flat points fall back to the identity (SolveForX)"), Flat.SolveForX(0.25f), 0.25f);

	const FInvertiblePiecewiseLinearFunction Duplicates(TArray<FVector2f>{ FVector2f(2.f, 2.f), FVector2f(2.f, 2.f) });
	TestEqual(TEXT("Duplicate points fall back to the identity"), Duplicates.SolveForY(3.f), 3.f);

	const FInvertiblePiecewiseLinearFunction Linear(TArray<FVector2f>{ FVector2f(0.f, 0.f), FVector2f(1.f, 2.f) });
	TestEqual(TEXT("A regular function is unchanged"), Linear.SolveForY(0.5f), 1.f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
