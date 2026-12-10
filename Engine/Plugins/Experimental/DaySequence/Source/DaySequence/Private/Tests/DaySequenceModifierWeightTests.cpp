// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DaySequenceModifierComponent.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

/** Signed distance to an axis aligned box, matching the box path of the modifier's volume distance. */
static float DaySequenceSubtractiveWeightTestBoxDistance(const FVector& Point, const FVector& Center, const FVector& Extent)
{
	const FVector Delta = (Point - Center).GetAbs() - Extent;
	return static_cast<float>(FVector::Max(Delta, FVector::ZeroVector).Length() + FMath::Min(Delta.GetMax(), 0.0));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightEmptyTest, "DaySequence.Modifier.SubtractiveWeight.Empty", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightEmptyTest::RunTest(const FString& Parameters)
{
	UTEST_EQUAL("Zero base weight", UE::DaySequence::ApplySubtractiveWeights(0.f, {}), 0.f);
	UTEST_EQUAL("Partial base weight", UE::DaySequence::ApplySubtractiveWeights(0.37f, {}), 0.37f);
	UTEST_EQUAL("Full base weight", UE::DaySequence::ApplySubtractiveWeights(1.f, {}), 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightFullTest, "DaySequence.Modifier.SubtractiveWeight.Full", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightFullTest::RunTest(const FString& Parameters)
{
	UTEST_EQUAL("Inside shape", UE::DaySequence::ComputeSubtractiveShapeWeight(-10.f, 100.f), 1.f);
	UTEST_EQUAL("Deep inside shape", UE::DaySequence::ComputeSubtractiveShapeWeight(-1000.f, 100.f), 1.f);
	UTEST_EQUAL("On shape surface", UE::DaySequence::ComputeSubtractiveShapeWeight(0.f, 100.f), 1.f);

	const float Full[] = { 1.f };
	UTEST_EQUAL("Full base weight", UE::DaySequence::ApplySubtractiveWeights(1.f, Full), 0.f);
	UTEST_EQUAL("Partial base weight", UE::DaySequence::ApplySubtractiveWeights(0.5f, Full), 0.f);

	const float FullAmongOthers[] = { 0.25f, 1.f, 0.5f };
	UTEST_EQUAL("Full among partial shapes", UE::DaySequence::ApplySubtractiveWeights(1.f, FullAmongOthers), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightPartialTest, "DaySequence.Modifier.SubtractiveWeight.Partial", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightPartialTest::RunTest(const FString& Parameters)
{
	// 25 units outside the shape with a 100 unit blend.
	const float Partial[] = { UE::DaySequence::ComputeSubtractiveShapeWeight(25.f, 100.f) };
	UTEST_NEARLY_EQUAL("Subtractive weight in fade band", Partial[0], 0.75f, UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Full base weight", UE::DaySequence::ApplySubtractiveWeights(1.f, Partial), 0.25f, UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Partial base weight", UE::DaySequence::ApplySubtractiveWeights(0.5f, Partial), 0.125f, UE_KINDA_SMALL_NUMBER);

	const float Zero[] = { 0.f };
	UTEST_NEARLY_EQUAL("Zero subtractive weight", UE::DaySequence::ApplySubtractiveWeights(0.6f, Zero), 0.6f, UE_KINDA_SMALL_NUMBER);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightMultipleTest, "DaySequence.Modifier.SubtractiveWeight.Multiple", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightMultipleTest::RunTest(const FString& Parameters)
{
	const float Mixed[] = { 0.5f, 0.2f, 0.75f };
	UTEST_NEARLY_EQUAL("Strongest shape wins", UE::DaySequence::ApplySubtractiveWeights(0.8f, Mixed), 0.8f * 0.25f, UE_KINDA_SMALL_NUMBER);

	const float Reordered[] = { 0.75f, 0.5f, 0.2f };
	UTEST_NEARLY_EQUAL("Order independent", UE::DaySequence::ApplySubtractiveWeights(0.8f, Reordered), UE::DaySequence::ApplySubtractiveWeights(0.8f, Mixed), UE_KINDA_SMALL_NUMBER);

	const float InsideOne[] = { 0.f, 0.6f, 0.f };
	UTEST_NEARLY_EQUAL("Inside one of several shapes", UE::DaySequence::ApplySubtractiveWeights(1.f, InsideOne), 0.4f, UE_KINDA_SMALL_NUMBER);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightOverlapTest, "DaySequence.Modifier.SubtractiveWeight.Overlap", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightOverlapTest::RunTest(const FString& Parameters)
{
	// Points outside both shapes, inside both fade bands, with a 100 unit blend.
	const float TwoHalves[] = { UE::DaySequence::ComputeSubtractiveShapeWeight(50.f, 100.f), UE::DaySequence::ComputeSubtractiveShapeWeight(50.f, 100.f) };
	UTEST_NEARLY_EQUAL("Overlapping half fade bands act as one", UE::DaySequence::ApplySubtractiveWeights(1.f, TwoHalves), 0.5f, UE_KINDA_SMALL_NUMBER);

	const float Half[] = { UE::DaySequence::ComputeSubtractiveShapeWeight(50.f, 100.f) };
	UTEST_NEARLY_EQUAL("Duplicate shape matches single shape", UE::DaySequence::ApplySubtractiveWeights(0.7f, TwoHalves), UE::DaySequence::ApplySubtractiveWeights(0.7f, Half), UE_KINDA_SMALL_NUMBER);

	const float FadeBands[] = { UE::DaySequence::ComputeSubtractiveShapeWeight(70.f, 100.f), UE::DaySequence::ComputeSubtractiveShapeWeight(40.f, 100.f) };
	UTEST_NEARLY_EQUAL("Overlapping fade bands", UE::DaySequence::ApplySubtractiveWeights(1.f, FadeBands), 0.4f, UE_KINDA_SMALL_NUMBER);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightOutsideTest, "DaySequence.Modifier.SubtractiveWeight.Outside", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightOutsideTest::RunTest(const FString& Parameters)
{
	// Points at or beyond the end of every fade band.
	const float OutsideAll[] = { UE::DaySequence::ComputeSubtractiveShapeWeight(100.f, 100.f), UE::DaySequence::ComputeSubtractiveShapeWeight(250.f, 100.f), UE::DaySequence::ComputeSubtractiveShapeWeight(UE_MAX_FLT, 100.f) };
	UTEST_EQUAL("Outside all shapes, full base weight", UE::DaySequence::ApplySubtractiveWeights(1.f, OutsideAll), 1.f);
	UTEST_EQUAL("Outside all shapes, partial base weight", UE::DaySequence::ApplySubtractiveWeights(0.45f, OutsideAll), 0.45f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightSubtractiveOnlyTest, "DaySequence.Modifier.SubtractiveWeight.SubtractiveOnly", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightSubtractiveOnlyTest::RunTest(const FString& Parameters)
{
	const float Full[] = { 1.f };
	const float Partial[] = { 0.5f, 0.25f };
	const float Outside[] = { 0.f };
	UTEST_EQUAL("Inside subtractive shape", UE::DaySequence::ApplySubtractiveWeights(0.f, Full), 0.f);
	UTEST_EQUAL("In subtractive fade band", UE::DaySequence::ApplySubtractiveWeights(0.f, Partial), 0.f);
	UTEST_EQUAL("Outside subtractive shape", UE::DaySequence::ApplySubtractiveWeights(0.f, Outside), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightClampTest, "DaySequence.Modifier.SubtractiveWeight.Clamp", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightClampTest::RunTest(const FString& Parameters)
{
	UTEST_EQUAL("Base weight above one", UE::DaySequence::ApplySubtractiveWeights(2.f, {}), 1.f);
	UTEST_EQUAL("Base weight below zero", UE::DaySequence::ApplySubtractiveWeights(-1.f, {}), 0.f);

	const float AboveOne[] = { 3.f };
	UTEST_EQUAL("Subtractive weight above one", UE::DaySequence::ApplySubtractiveWeights(1.f, AboveOne), 0.f);

	const float BelowZero[] = { -2.f };
	UTEST_EQUAL("Subtractive weight below zero", UE::DaySequence::ApplySubtractiveWeights(0.5f, BelowZero), 0.5f);

	const float Half[] = { 0.5f };
	UTEST_NEARLY_EQUAL("Base weight above one with partial shape", UE::DaySequence::ApplySubtractiveWeights(4.f, Half), 0.5f, UE_KINDA_SMALL_NUMBER);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightFadeBandTest, "DaySequence.Modifier.SubtractiveWeight.FadeBand", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightFadeBandTest::RunTest(const FString& Parameters)
{
	const FVector Center = FVector::ZeroVector;
	const FVector Extent(100.0, 100.0, 100.0);
	const float BlendAmount = 100.f;

	auto WeightAt = [&](const FVector& Point, float BaseWeight)
	{
		const float Subtractive[] = { UE::DaySequence::ComputeSubtractiveShapeWeight(DaySequenceSubtractiveWeightTestBoxDistance(Point, Center, Extent), BlendAmount) };
		return UE::DaySequence::ApplySubtractiveWeights(BaseWeight, Subtractive);
	};

	UTEST_EQUAL("Inside shape", WeightAt(FVector(50.0, 0.0, 0.0), 1.f), 0.f);
	UTEST_EQUAL("On shape face", WeightAt(FVector(100.0, 0.0, 0.0), 1.f), 0.f);
	UTEST_NEARLY_EQUAL("10 units into fade band", WeightAt(FVector(110.0, 0.0, 0.0), 0.8f), 0.8f * 0.1f, UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Middle of fade band", WeightAt(FVector(150.0, 0.0, 0.0), 1.f), 0.5f, UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("75 units into fade band", WeightAt(FVector(0.0, -175.0, 0.0), 1.f), 0.75f, UE_KINDA_SMALL_NUMBER);
	UTEST_EQUAL("End of fade band", WeightAt(FVector(200.0, 0.0, 0.0), 1.f), 1.f);
	UTEST_EQUAL("Beyond fade band", WeightAt(FVector(0.0, 0.0, 400.0), 0.6f), 0.6f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightHardEdgeTest, "DaySequence.Modifier.SubtractiveWeight.HardEdge", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightHardEdgeTest::RunTest(const FString& Parameters)
{
	for (const float BlendAmount : { 0.f, -50.f })
	{
		UTEST_EQUAL(*FString::Printf(TEXT("Inside shape, BlendAmount %f"), BlendAmount), UE::DaySequence::ComputeSubtractiveShapeWeight(-1.f, BlendAmount), 1.f);
		UTEST_EQUAL(*FString::Printf(TEXT("On shape surface, BlendAmount %f"), BlendAmount), UE::DaySequence::ComputeSubtractiveShapeWeight(0.f, BlendAmount), 1.f);
		UTEST_EQUAL(*FString::Printf(TEXT("Just outside shape, BlendAmount %f"), BlendAmount), UE::DaySequence::ComputeSubtractiveShapeWeight(0.01f, BlendAmount), 0.f);
		UTEST_EQUAL(*FString::Printf(TEXT("Far outside shape, BlendAmount %f"), BlendAmount), UE::DaySequence::ComputeSubtractiveShapeWeight(500.f, BlendAmount), 0.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDaySequenceModifierSubtractiveWeightSeamTest, "DaySequence.Modifier.SubtractiveWeight.Seam", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FDaySequenceModifierSubtractiveWeightSeamTest::RunTest(const FString& Parameters)
{
	// Two boxes sharing the face at X = 0.
	const FVector CenterA(-100.0, 0.0, 0.0);
	const FVector CenterB(100.0, 0.0, 0.0);
	const FVector Extent(100.0, 100.0, 100.0);

	for (const float BlendAmount : { 100.f, 0.f })
	{
		const FVector FacePoint(0.0, 25.0, -40.0);
		const float FaceSubtractive[] = {
			UE::DaySequence::ComputeSubtractiveShapeWeight(DaySequenceSubtractiveWeightTestBoxDistance(FacePoint, CenterA, Extent), BlendAmount),
			UE::DaySequence::ComputeSubtractiveShapeWeight(DaySequenceSubtractiveWeightTestBoxDistance(FacePoint, CenterB, Extent), BlendAmount)
		};
		UTEST_EQUAL(*FString::Printf(TEXT("Shared face, BlendAmount %f"), BlendAmount), UE::DaySequence::ApplySubtractiveWeights(1.f, FaceSubtractive), 0.f);

		for (int32 Step = -15; Step <= 15; ++Step)
		{
			const FVector Point(Step * 10.0, 25.0, -40.0);
			const float Subtractive[] = {
				UE::DaySequence::ComputeSubtractiveShapeWeight(DaySequenceSubtractiveWeightTestBoxDistance(Point, CenterA, Extent), BlendAmount),
				UE::DaySequence::ComputeSubtractiveShapeWeight(DaySequenceSubtractiveWeightTestBoxDistance(Point, CenterB, Extent), BlendAmount)
			};
			UTEST_EQUAL(*FString::Printf(TEXT("Full base weight at X %f, BlendAmount %f"), Point.X, BlendAmount), UE::DaySequence::ApplySubtractiveWeights(1.f, Subtractive), 0.f);
			UTEST_EQUAL(*FString::Printf(TEXT("Partial base weight at X %f, BlendAmount %f"), Point.X, BlendAmount), UE::DaySequence::ApplySubtractiveWeights(0.5f, Subtractive), 0.f);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
