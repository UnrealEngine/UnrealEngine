// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/MassCharacterLocomotionSelection.h"
#include "Misc/AutomationTest.h"

namespace UE::MassCharacters::Locomotion::Tests
{
	static FMassCharacterDirectionalAnimationEntry MakeEntry(const float Min, const float Max,
		const int32 SequenceIndex, const float Center)
	{
		FMassCharacterDirectionalAnimationEntry Entry;
		Entry.MinAngle = Min;
		Entry.MaxAngle = Max;
		Entry.CenterAngle = Center;
		Entry.AutoPlayData.SequenceIndex = SequenceIndex;
		return Entry;
	}

	/** Four quadrants covering the circle, with the backward entry wrapping the seam. */
	static TArray<FMassCharacterDirectionalAnimationEntry> MakeFourWaySet()
	{
		return {
			MakeEntry(-45.0f,   45.0f, 10,    0.0f),  // forward
			MakeEntry( 45.0f,  135.0f, 11,   90.0f),  // right
			MakeEntry(135.0f, -135.0f, 12,  180.0f),  // backward, wraps
			MakeEntry(-135.0f, -45.0f, 13,  -90.0f),  // left
		};
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionRangeSeamTest,
	"System.Mass.Characters.Locomotion.RangeHandlesTheSeam",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionRangeSeamTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	// Half open, so adjacent ranges cannot both claim their shared edge.
	TestTrue(TEXT("Min edge is inclusive"), IsAngleInRange(45.0f, 45.0f, 135.0f));
	TestFalse(TEXT("Max edge is exclusive"), IsAngleInRange(135.0f, 45.0f, 135.0f));
	TestTrue(TEXT("Interior angle matches"), IsAngleInRange(90.0f, 45.0f, 135.0f));
	TestFalse(TEXT("Angle below the range does not match"), IsAngleInRange(44.0f, 45.0f, 135.0f));

	// +180 is reachable and -180 is not, so an entry ending at +180 has to include it.
	TestTrue(TEXT("A range ending at +180 includes +180"), IsAngleInRange(180.0f, 135.0f, 180.0f));

	// Wrapping range: covers 135..180 and -180..-135.
	TestTrue(TEXT("Wrapping range matches above the seam"), IsAngleInRange(170.0f, 135.0f, -135.0f));
	TestTrue(TEXT("Wrapping range matches at +180"), IsAngleInRange(180.0f, 135.0f, -135.0f));
	TestTrue(TEXT("Wrapping range matches below the seam"), IsAngleInRange(-170.0f, 135.0f, -135.0f));
	TestFalse(TEXT("Wrapping range excludes its far edge"), IsAngleInRange(-135.0f, 135.0f, -135.0f));
	TestFalse(TEXT("Wrapping range excludes the opposite side"), IsAngleInRange(0.0f, 135.0f, -135.0f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionHysteresisTest,
	"System.Mass.Characters.Locomotion.HysteresisHoldsAcrossTheSeam",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionHysteresisTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	// Edge distance is a normalized delta, so stickiness still works across the +/-180 seam.
	TestTrue(TEXT("Stickiness reaches back across the seam"),
		IsAngleInWidenedRange(179.0f, -180.0f, -135.0f, /*Hysteresis*/ 10.0f));
	TestFalse(TEXT("Stickiness does not reach further than the hysteresis"),
		IsAngleInWidenedRange(150.0f, -180.0f, -135.0f, /*Hysteresis*/ 10.0f));

	// Ordinary edges widen on both sides.
	TestTrue(TEXT("Widens below the min edge"), IsAngleInWidenedRange(40.0f, 45.0f, 135.0f, 10.0f));
	TestTrue(TEXT("Widens above the max edge"), IsAngleInWidenedRange(140.0f, 45.0f, 135.0f, 10.0f));
	TestFalse(TEXT("Does not widen past the hysteresis"), IsAngleInWidenedRange(30.0f, 45.0f, 135.0f, 10.0f));

	// Zero hysteresis has to behave exactly like the plain range test.
	TestTrue(TEXT("Zero hysteresis still matches the interior"), IsAngleInWidenedRange(90.0f, 45.0f, 135.0f, 0.0f));
	TestFalse(TEXT("Zero hysteresis does not widen"), IsAngleInWidenedRange(44.0f, 45.0f, 135.0f, 0.0f));
	TestTrue(TEXT("Zero hysteresis keeps the inclusive min edge"), IsAngleInWidenedRange(45.0f, 45.0f, 135.0f, 0.0f));

	// The edge is zero degrees past itself, so it passes a distance test that is not gated on the hysteresis.
	TestFalse(TEXT("Zero hysteresis keeps the max edge exclusive"), IsAngleInWidenedRange(135.0f, 45.0f, 135.0f, 0.0f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionSelectionTest,
	"System.Mass.Characters.Locomotion.SelectionPrefersTheHeldEntry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionSelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;
	using namespace UE::MassCharacters::Locomotion::Tests;

	const TArray<FMassCharacterDirectionalAnimationEntry> Entries = MakeFourWaySet();

	// With nothing held, the plain range match wins.
	const FMassCharacterDirectionalAnimationEntry* Picked =
		SelectDirectionalEntry(Entries, 90.0f, /*CurrentSequenceIndex*/ INDEX_NONE, /*Hysteresis*/ 10.0f);
	TestNotNull(TEXT("A covered angle selects an entry"), Picked);
	TestEqual(TEXT("Right quadrant selected"), Picked ? Picked->AutoPlayData.SequenceIndex : -1, 11);

	// Just past the forward/right boundary, still holding forward: stickiness keeps forward.
	Picked = SelectDirectionalEntry(Entries, 50.0f, /*CurrentSequenceIndex*/ 10, /*Hysteresis*/ 10.0f);
	TestEqual(TEXT("Held entry survives just past its edge"), Picked ? Picked->AutoPlayData.SequenceIndex : -1, 10);

	// Far enough past and it gives way.
	Picked = SelectDirectionalEntry(Entries, 70.0f, /*CurrentSequenceIndex*/ 10, /*Hysteresis*/ 10.0f);
	TestEqual(TEXT("Held entry gives way beyond the hysteresis"), Picked ? Picked->AutoPlayData.SequenceIndex : -1, 11);

	// Holding an entry that no longer exists in the set must not wedge selection.
	Picked = SelectDirectionalEntry(Entries, 90.0f, /*CurrentSequenceIndex*/ 999, /*Hysteresis*/ 10.0f);
	TestEqual(TEXT("An unknown held index falls back to the range match"),
		Picked ? Picked->AutoPlayData.SequenceIndex : -1, 11);

	// Only the first entry carrying the held index is widened. Two entries can share a clip, and widening
	// every one of them would let a distant entry reclaim the angle purely because it reuses the sequence.
	const TArray<FMassCharacterDirectionalAnimationEntry> SharedIndex = {
		MakeEntry(-45.0f,   45.0f, 10,    0.0f),
		MakeEntry( 45.0f,  135.0f, 11,   90.0f),
		MakeEntry(135.0f, -135.0f, 12,  180.0f),
		MakeEntry(-135.0f, -45.0f, 10,  -90.0f),  // same clip as forward
	};

	// -140 sits inside the backward entry, and within hysteresis of the left entry's min edge. The left
	// entry shares the held index but comes second, so the plain range match wins.
	Picked = SelectDirectionalEntry(SharedIndex, -140.0f, /*CurrentSequenceIndex*/ 10, /*Hysteresis*/ 10.0f);
	TestEqual(TEXT("Only the first entry with the held index is widened"),
		Picked ? Picked->AutoPlayData.SequenceIndex : -1, 12);

	// An incomplete set returns null so the caller can fall back to its idle.
	const TArray<FMassCharacterDirectionalAnimationEntry> Sparse = { MakeEntry(-45.0f, 45.0f, 10, 0.0f) };
	TestNull(TEXT("An uncovered angle selects nothing"),
		SelectDirectionalEntry(Sparse, 180.0f, INDEX_NONE, 10.0f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionCoverageTest,
	"System.Mass.Characters.Locomotion.CoverageDetectsGaps",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;
	using namespace UE::MassCharacters::Locomotion::Tests;

	// The validator logs an error on failure, so the failing cases expect one.
	TestTrue(TEXT("A full four way set is complete"),
		IsDirectionalCoverageComplete(MakeFourWaySet(), TEXT("FourWay")));

	// A single entry spanning the whole circle via the seam is complete.
	const TArray<FMassCharacterDirectionalAnimationEntry> FullCircle = { MakeEntry(-180.0f, 180.0f, 10, 0.0f) };
	TestTrue(TEXT("One entry spanning the circle is complete"),
		IsDirectionalCoverageComplete(FullCircle, TEXT("FullCircle")));

	AddExpectedError(TEXT("has a gap starting at"), EAutomationExpectedMessageFlags::Contains, 0);
	const TArray<FMassCharacterDirectionalAnimationEntry> Gapped = {
		MakeEntry(-180.0f, 0.0f, 10, -90.0f),
		MakeEntry(  45.0f, 180.0f, 11, 90.0f),   // leaves 0..45 uncovered
	};
	TestFalse(TEXT("A gap is detected"), IsDirectionalCoverageComplete(Gapped, TEXT("Gapped")));

	// A wrapping entry covers two arcs, so on its own it leaves the span between them uncovered.
	AddExpectedError(TEXT("has a gap starting at"), EAutomationExpectedMessageFlags::Contains, 0);
	const TArray<FMassCharacterDirectionalAnimationEntry> WrapOnly = { MakeEntry(90.0f, -90.0f, 10, 180.0f) };
	TestFalse(TEXT("A lone wrapping entry leaves the opposite half uncovered"),
		IsDirectionalCoverageComplete(WrapOnly, TEXT("WrapOnly")));

	// Filling that span completes it, so both arcs of the wrapping entry counted.
	const TArray<FMassCharacterDirectionalAnimationEntry> WrapPlusFront = {
		MakeEntry( 90.0f, -90.0f, 10, 180.0f),
		MakeEntry(-90.0f,  90.0f, 11,   0.0f),
	};
	TestTrue(TEXT("Both arcs of a wrapping entry count toward coverage"),
		IsDirectionalCoverageComplete(WrapPlusFront, TEXT("WrapPlusFront")));

	AddExpectedError(TEXT("is empty"), EAutomationExpectedMessageFlags::Contains, 1);
	TestFalse(TEXT("An empty set is incomplete"),
		IsDirectionalCoverageComplete(TConstArrayView<FMassCharacterDirectionalAnimationEntry>(), TEXT("Empty")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionPlayRateQuantizationTest,
	"System.Mass.Characters.Locomotion.PlayRateAlphaQuantizes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionPlayRateQuantizationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	// Rounding the alpha keeps the authored minimum and maximum exactly reachable.
	TestEqual(TEXT("Zero alpha stays zero"), QuantizeSpeedAlpha(0.0f, 32.0f), 0.0f);
	TestEqual(TEXT("Full alpha stays one"), QuantizeSpeedAlpha(1.0f, 32.0f), 1.0f);

	// Neighbouring inputs collapse onto the same bucket, so a jittering speed stops re-pushing a rate.
	const float A = QuantizeSpeedAlpha(0.500f, 4.0f);
	const float B = QuantizeSpeedAlpha(0.510f, 4.0f);
	TestEqual(TEXT("Nearby alphas collapse to one bucket"), A, B);
	TestEqual(TEXT("Bucket lands on a quarter"), A, 0.5f);

	// Disabled quantization must pass the value through untouched.
	TestEqual(TEXT("Zero steps disables quantization"), QuantizeSpeedAlpha(0.37f, 0.0f), 0.37f);
	TestEqual(TEXT("Negative steps disables quantization"), QuantizeSpeedAlpha(0.37f, -1.0f), 0.37f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionDirectionAngleTest,
	"System.Mass.Characters.Locomotion.DirectionIsMeasuredAgainstFacing",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionDirectionAngleTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	float Speed = 0.0f;

	// Facing down world X, so world axes read straight off as local directions.
	const FTransform Facing = FTransform::Identity;
	TestTrue(TEXT("Moving forward reads as zero"),
		FMath::IsNearlyEqual(ComputeDirectionAngle(Facing, FVector(100.0f, 0.0f, 0.0f), Speed), 0.0f, 0.01f));
	TestTrue(TEXT("Forward speed is the ground speed"), FMath::IsNearlyEqual(Speed, 100.0f, 0.01f));

	TestTrue(TEXT("Moving right reads as +90"),
		FMath::IsNearlyEqual(ComputeDirectionAngle(Facing, FVector(0.0f, 100.0f, 0.0f), Speed), 90.0f, 0.01f));
	TestTrue(TEXT("Moving left reads as -90"),
		FMath::IsNearlyEqual(ComputeDirectionAngle(Facing, FVector(0.0f, -100.0f, 0.0f), Speed), -90.0f, 0.01f));
	TestTrue(TEXT("Moving backward reads as 180"),
		FMath::IsNearlyEqual(FMath::Abs(ComputeDirectionAngle(Facing, FVector(-100.0f, 0.0f, 0.0f), Speed)),
			180.0f, 0.01f));

	// Ground speed reads the horizontal component only.
	ComputeDirectionAngle(Facing, FVector(100.0f, 0.0f, 900.0f), Speed);
	TestTrue(TEXT("Vertical velocity stays out of the ground speed"), FMath::IsNearlyEqual(Speed, 100.0f, 0.01f));

	// The angle is relative to facing, so the same world velocity reads differently when turned.
	const FTransform Turned(FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0f)));
	TestTrue(TEXT("Turned right, world forward reads as -90"),
		FMath::IsNearlyEqual(ComputeDirectionAngle(Turned, FVector(100.0f, 0.0f, 0.0f), Speed), -90.0f, 0.01f));
	TestTrue(TEXT("Turned right, moving along facing reads as zero"),
		FMath::IsNearlyEqual(ComputeDirectionAngle(Turned, FVector(0.0f, 100.0f, 0.0f), Speed), 0.0f, 0.01f));

	// Standing still has no direction to report and no speed.
	TestTrue(TEXT("At rest reports zero"),
		FMath::IsNearlyEqual(ComputeDirectionAngle(Facing, FVector::ZeroVector, Speed), 0.0f, 0.01f));
	TestTrue(TEXT("At rest has no speed"), FMath::IsNearlyEqual(Speed, 0.0f, 0.01f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionFacingStepTest,
	"System.Mass.Characters.Locomotion.FacingStepsAcrossTheSeam",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionFacingStepTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	// An align speed at or below zero snaps, which is how a config opts out of easing.
	TestEqual(TEXT("Zero align speed snaps"), StepFacingAngle(0.0f, 90.0f, 0.0f, 1.0f), 90.0f);
	TestEqual(TEXT("Negative align speed snaps"), StepFacingAngle(0.0f, 90.0f, -1.0f, 1.0f), 90.0f);

	// The step is bounded by AlignSpeed * DeltaTime.
	TestTrue(TEXT("A far target is approached at the align speed"),
		FMath::IsNearlyEqual(StepFacingAngle(0.0f, 90.0f, 45.0f, 1.0f), 45.0f, 0.01f));
	TestTrue(TEXT("Half the time steps half as far"),
		FMath::IsNearlyEqual(StepFacingAngle(0.0f, 90.0f, 45.0f, 0.5f), 22.5f, 0.01f));

	// A target inside one step is reached exactly, so the angle settles on it.
	TestTrue(TEXT("A near target is reached"),
		FMath::IsNearlyEqual(StepFacingAngle(80.0f, 90.0f, 45.0f, 1.0f), 90.0f, 0.01f));

	// Crossing the seam takes the short way round.
	TestTrue(TEXT("Stepping past +180 wraps to the negative side"),
		FMath::IsNearlyEqual(StepFacingAngle(170.0f, -170.0f, 45.0f, 1.0f), -170.0f, 0.01f));
	TestTrue(TEXT("Stepping below -180 wraps to the positive side"),
		FMath::IsNearlyEqual(StepFacingAngle(-170.0f, 170.0f, 45.0f, 1.0f), 170.0f, 0.01f));

	// A clamped step across the seam stays within -180 to +180.
	const float Stepped = StepFacingAngle(175.0f, -5.0f, 45.0f, 1.0f);
	TestTrue(TEXT("A clamped step stays in range"), Stepped >= -180.0f && Stepped <= 180.0f);
	TestTrue(TEXT("A clamped step moves toward the target across the seam"),
		FMath::IsNearlyEqual(Stepped, -140.0f, 0.01f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassLocomotionFacingRotationTest,
	"System.Mass.Characters.Locomotion.FacingRotationComposesFromTheBase",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassLocomotionFacingRotationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	// Degrees in, yaw out, on the up axis alone.
	for (const float Angle : { -90.0f, -20.0f, 0.0f, 20.0f, 90.0f })
	{
		const FRotator Rotated = MakeFacingRotation(Angle).Rotator();
		TestTrue(TEXT("Yaw round trips through the rotation"), FMath::IsNearlyEqual(Rotated.Yaw, Angle, 0.01f));
		TestTrue(TEXT("Pitch stays flat"), FMath::IsNearlyZero(Rotated.Pitch, 0.01f));
		TestTrue(TEXT("Roll stays flat"), FMath::IsNearlyZero(Rotated.Roll, 0.01f));
	}

	TestTrue(TEXT("A zero offset is the identity"),
		MakeFacingRotation(0.0f).Equals(FQuat::Identity, UE_KINDA_SMALL_NUMBER));

	// Composing onto the base yields the two angles summed, which is what the sink writes each frame.
	const FQuat Base(FVector::UpVector, FMath::DegreesToRadians(30.0f));
	const FQuat Composed = Base * MakeFacingRotation(20.0f);
	TestTrue(TEXT("Composition sums the two yaws"),
		FMath::IsNearlyEqual(FRotator::NormalizeAxis(Composed.Rotator().Yaw), 50.0f, 0.01f));

	// Dropping the offset returns exactly to the base, so a decaying angle leaves nothing behind.
	const FQuat Cleared = Base * MakeFacingRotation(0.0f);
	TestTrue(TEXT("Clearing the offset returns to the base"), Cleared.Equals(Base, UE_KINDA_SMALL_NUMBER));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
