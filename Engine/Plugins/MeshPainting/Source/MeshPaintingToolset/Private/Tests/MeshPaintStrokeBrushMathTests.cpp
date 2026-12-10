// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintStrokeBrushMath.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintStrokeBrushMathTest, "Editor.MeshPainting.Toolset.StrokeBrushMath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintStrokeBrushMathTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingToolset;

	const float Tolerance = 1.e-4f;

	TestNearlyEqual(TEXT("Radius up is 1.1 times"), StepBrushRadius(100.0f, 1), 110.0f, Tolerance);
	TestNearlyEqual(TEXT("Radius down is divided by 1.1"), StepBrushRadius(110.0f, -1), 100.0f, Tolerance);
	TestNearlyEqual(TEXT("Radius up stops at 50000"), StepBrushRadius(49000.0f, 1), 50000.0f, Tolerance);
	TestNearlyEqual(TEXT("Radius down stops at 1"), StepBrushRadius(1.05f, -1), 1.0f, Tolerance);
	TestNearlyEqual(TEXT("Radius up from below 1 is clamped to 1"), StepBrushRadius(0.5f, 1), 1.0f, Tolerance);
	TestNearlyEqual(TEXT("Radius up goes past 50000 under a larger maximum"), StepBrushRadius(60000.0f, 1, 200000.0f), 66000.0f, 1.e-1f);
	TestNearlyEqual(TEXT("Radius up stops at a larger maximum"), StepBrushRadius(190000.0f, 1, 200000.0f), 200000.0f, 1.e-1f);
	TestNearlyEqual(TEXT("Radius down stops at a larger minimum"), StepBrushRadius(105.0f, -1, 200000.0f, 100.0f), 100.0f, Tolerance);

	TestNearlyEqual(TEXT("Nice value of 127 is 100"), RoundDownToNiceValue(127.0), 100.0, 1.e-9);
	TestNearlyEqual(TEXT("Nice value of 499 is 200"), RoundDownToNiceValue(499.0), 200.0, 1.e-9);
	TestNearlyEqual(TEXT("Nice value of 7.3 is 5"), RoundDownToNiceValue(7.3), 5.0, 1.e-9);
	TestNearlyEqual(TEXT("Nice value of 0.03 is 0.02"), RoundDownToNiceValue(0.03), 0.02, 1.e-9);
	TestNearlyEqual(TEXT("A nice value stays"), RoundDownToNiceValue(50.0), 50.0, 1.e-9);
	TestNearlyEqual(TEXT("Nothing below zero"), RoundDownToNiceValue(0.0), 0.0, 1.e-9);
	TestNearlyEqual(TEXT("A power of ten stays, though its logarithm rounds down"), RoundDownToNiceValue(1000.0), 1000.0, 1.e-9);
	TestNearlyEqual(TEXT("A large power of ten stays"), RoundDownToNiceValue(100000.0), 100000.0, 1.e-9);
	TestNearlyEqual(TEXT("A small power of ten stays"), RoundDownToNiceValue(0.001), 0.001, 1.e-12);
	TestNearlyEqual(TEXT("Five times a power of ten stays"), RoundDownToNiceValue(5000.0), 5000.0, 1.e-9);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
