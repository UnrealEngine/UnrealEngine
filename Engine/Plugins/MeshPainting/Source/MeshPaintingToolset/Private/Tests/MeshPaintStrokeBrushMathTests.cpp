// Copyright Epic Games, Inc. All Rights Reserved.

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

	TestNearlyEqual(TEXT("Strength up by 0.02"), StepBrushStrength(0.5f, 1), 0.52f, Tolerance);
	TestNearlyEqual(TEXT("Strength down by 0.02"), StepBrushStrength(0.5f, -1), 0.48f, Tolerance);
	TestNearlyEqual(TEXT("Strength up stops at 1"), StepBrushStrength(0.99f, 1), 1.0f, Tolerance);
	TestNearlyEqual(TEXT("Strength down stops at 0"), StepBrushStrength(0.01f, -1), 0.0f, Tolerance);

	TestNearlyEqual(TEXT("Softer lowers the hardness by 0.02"), StepBrushSoftness(0.5f, 1), 0.48f, Tolerance);
	TestNearlyEqual(TEXT("Harder raises the hardness by 0.02"), StepBrushSoftness(0.5f, -1), 0.52f, Tolerance);
	TestNearlyEqual(TEXT("Softer stops at hardness 0"), StepBrushSoftness(0.01f, 1), 0.0f, Tolerance);
	TestNearlyEqual(TEXT("Harder stops at hardness 1"), StepBrushSoftness(0.99f, -1), 1.0f, Tolerance);

	TestNearlyEqual(TEXT("First radius is an eighth of the target"), ComputeInitialBrushRadius(400.0), 50.0f, Tolerance);
	TestNearlyEqual(TEXT("First radius on a small target is at least 1"), ComputeInitialBrushRadius(4.0), 1.0f, Tolerance);
	TestNearlyEqual(TEXT("First radius on a large target is at most 1000"), ComputeInitialBrushRadius(100000.0), 1000.0f, Tolerance);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
