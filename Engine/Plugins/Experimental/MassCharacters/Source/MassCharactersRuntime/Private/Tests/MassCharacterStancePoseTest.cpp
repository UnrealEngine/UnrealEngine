// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/MassCharacterLocomotionFragments.h"
#include "Animation/MassCharacterLocomotionSelection.h"
#include "Misc/AutomationTest.h"

namespace UE::MassCharacters::Locomotion::StanceTests
{
	static FMassCharacterDirectionalAnimationEntry MakeEntry(const float Min, const float Max,
		const int32 SequenceIndex, const float Center)
	{
		FMassCharacterDirectionalAnimationEntry Entry;
		Entry.MinAngle = Min;
		Entry.MaxAngle = Max;
		Entry.CenterAngle = Center;
		Entry.AutoPlayData.SequenceIndex = SequenceIndex;
		Entry.AutoPlayData.PlayRate = 1.0f;
		return Entry;
	}

	static FMassCharacterStanceAnimSet MakeStanceSet(const int32 IdleSequence)
	{
		FMassCharacterStanceAnimSet Set;
		Set.IdleAnimation.SequenceIndex = IdleSequence;
		Set.IdleAnimation.PlayRate = 1.0f;
		Set.DirectionalAnimations = {
			MakeEntry(-45.0f,   45.0f, 10,    0.0f),
			MakeEntry( 45.0f,  135.0f, 11,   90.0f),
			MakeEntry(135.0f, -135.0f, 12,  180.0f),
			MakeEntry(-135.0f, -45.0f, 13,  -90.0f),
		};
		return Set;
	}

	static FMassCharacterLocomotionTuning MakeTuning()
	{
		FMassCharacterLocomotionTuning Tuning;
		Tuning.SpeedThreshold = 5.0f;
		Tuning.ReferenceSpeed = 0.0f;   // play rate scaling off by default
		Tuning.DirectionalHysteresis = 0.0f;
		return Tuning;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassStanceIdleFallbackTest,
	"System.Mass.Characters.Stance.IdleBelowThreshold",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassStanceIdleFallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;
	using namespace UE::MassCharacters::Locomotion::StanceTests;

	const FMassCharacterStanceAnimSet Set = MakeStanceSet(/*IdleSequence*/ 99);
	const FMassCharacterLocomotionTuning Tuning = MakeTuning();

	// At rest the idle plays regardless of what direction the (zero) velocity implies.
	FStancePose Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 0.0f, /*Direction*/ 0.0f, INDEX_NONE);
	TestEqual(TEXT("At rest selects the idle"), Pose.Pose.SequenceIndex, 99);
	TestFalse(TEXT("At rest is not directional"), Pose.bUsedDirectional);
	TestEqual(TEXT("At rest has no center angle"), Pose.CenterAngle, 0.0f);

	// Exactly at the threshold still counts as at rest, so the comparison cannot flicker on equality.
	Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 5.0f, 0.0f, INDEX_NONE);
	TestEqual(TEXT("At the threshold selects the idle"), Pose.Pose.SequenceIndex, 99);

	Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 5.1f, 0.0f, INDEX_NONE);
	TestEqual(TEXT("Above the threshold selects a directional clip"), Pose.Pose.SequenceIndex, 10);
	TestTrue(TEXT("Above the threshold is directional"), Pose.bUsedDirectional);

	// Validation reports a gap but cannot stop the spawn, so the runtime falls back.
	FMassCharacterStanceAnimSet Sparse;
	Sparse.IdleAnimation.SequenceIndex = 99;
	Sparse.DirectionalAnimations = { MakeEntry(-45.0f, 45.0f, 10, 0.0f) };
	Pose = EvaluateStancePose(Sparse, Tuning, /*Speed*/ 100.0f, /*Direction*/ 180.0f, INDEX_NONE);
	TestEqual(TEXT("An uncovered direction falls back to the idle"), Pose.Pose.SequenceIndex, 99);
	TestFalse(TEXT("The fallback is not directional"), Pose.bUsedDirectional);

	// A stance with no directional clips at all is legal: it holds its idle at any speed.
	FMassCharacterStanceAnimSet IdleOnly;
	IdleOnly.IdleAnimation.SequenceIndex = 42;
	Pose = EvaluateStancePose(IdleOnly, Tuning, /*Speed*/ 500.0f, 0.0f, INDEX_NONE);
	TestEqual(TEXT("An idle only stance holds its idle when moving"), Pose.Pose.SequenceIndex, 42);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassStancePlayRateTest,
	"System.Mass.Characters.Stance.PlayRateScalesDirectionalOnly",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassStancePlayRateTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;
	using namespace UE::MassCharacters::Locomotion::StanceTests;

	const FMassCharacterStanceAnimSet Set = MakeStanceSet(/*IdleSequence*/ 99);

	FMassCharacterLocomotionTuning Tuning = MakeTuning();
	Tuning.ReferenceSpeed = 105.0f;   // threshold 5 -> reference 105, so a 100 wide band
	Tuning.MinPlayRate = 0.5f;
	Tuning.MaxPlayRate = 2.0f;
	Tuning.PlayRateAlphaSteps = 0.0f; // unquantized, so the arithmetic is checkable

	// Just above the threshold is the bottom of the band.
	FStancePose Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 5.0f + UE_KINDA_SMALL_NUMBER, 0.0f, INDEX_NONE);
	TestTrue(TEXT("Bottom of the band is MinPlayRate"), FMath::IsNearlyEqual(Pose.Pose.PlayRate, 0.5f, 0.01f));

	// At and beyond the reference speed it clamps to the top.
	Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 105.0f, 0.0f, INDEX_NONE);
	TestTrue(TEXT("Top of the band is MaxPlayRate"), FMath::IsNearlyEqual(Pose.Pose.PlayRate, 2.0f, 0.01f));
	Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 10000.0f, 0.0f, INDEX_NONE);
	TestTrue(TEXT("Beyond the reference speed clamps"), FMath::IsNearlyEqual(Pose.Pose.PlayRate, 2.0f, 0.01f));

	// Halfway.
	Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 55.0f, 0.0f, INDEX_NONE);
	TestTrue(TEXT("Midband interpolates"), FMath::IsNearlyEqual(Pose.Pose.PlayRate, 1.25f, 0.01f));

	// The idle keeps its authored rate, since it is the pose reached while not moving.
	FMassCharacterStanceAnimSet IdleOnly;
	IdleOnly.IdleAnimation.SequenceIndex = 42;
	IdleOnly.IdleAnimation.PlayRate = 1.0f;
	Pose = EvaluateStancePose(IdleOnly, Tuning, /*Speed*/ 105.0f, 0.0f, INDEX_NONE);
	TestTrue(TEXT("Idle fallback keeps its authored rate"), FMath::IsNearlyEqual(Pose.Pose.PlayRate, 1.0f, 0.01f));

	// Scaling is opt-in: a reference speed at or below the threshold leaves the authored rate alone.
	Tuning.ReferenceSpeed = 0.0f;
	Pose = EvaluateStancePose(Set, Tuning, /*Speed*/ 55.0f, 0.0f, INDEX_NONE);
	TestTrue(TEXT("No reference speed leaves the rate authored"), FMath::IsNearlyEqual(Pose.Pose.PlayRate, 1.0f, 0.01f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassStanceSharesSelectionTest,
	"System.Mass.Characters.Stance.StancesShareSelectionBehaviour",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassStanceSharesSelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;
	using namespace UE::MassCharacters::Locomotion::StanceTests;

	// Two clip sets through one evaluator, so their selection behaviour cannot drift apart.
	const FMassCharacterStanceAnimSet Stand = MakeStanceSet(/*IdleSequence*/ 99);

	FMassCharacterStanceAnimSet Crouch;
	Crouch.IdleAnimation.SequenceIndex = 199;
	Crouch.DirectionalAnimations = {
		MakeEntry(-45.0f,   45.0f, 110,    0.0f),
		MakeEntry( 45.0f,  135.0f, 111,   90.0f),
		MakeEntry(135.0f, -135.0f, 112,  180.0f),
		MakeEntry(-135.0f, -45.0f, 113,  -90.0f),
	};

	FMassCharacterLocomotionTuning Tuning = MakeTuning();
	Tuning.DirectionalHysteresis = 10.0f;

	// Same direction picks the corresponding quadrant in each set.
	const FStancePose StandPose = EvaluateStancePose(Stand, Tuning, 50.0f, 90.0f, INDEX_NONE);
	const FStancePose CrouchPose = EvaluateStancePose(Crouch, Tuning, 50.0f, 90.0f, INDEX_NONE);
	TestEqual(TEXT("Stand picks its right quadrant"), StandPose.Pose.SequenceIndex, 11);
	TestEqual(TEXT("Crouch picks its right quadrant"), CrouchPose.Pose.SequenceIndex, 111);
	TestEqual(TEXT("Both report the same authored facing"), StandPose.CenterAngle, CrouchPose.CenterAngle);

	// Hysteresis behaves the same in both, keyed off each set's own sequence index.
	const FStancePose StandHeld = EvaluateStancePose(Stand, Tuning, 50.0f, 50.0f, /*Held*/ 10);
	const FStancePose CrouchHeld = EvaluateStancePose(Crouch, Tuning, 50.0f, 50.0f, /*Held*/ 110);
	TestEqual(TEXT("Stand holds its forward clip"), StandHeld.Pose.SequenceIndex, 10);
	TestEqual(TEXT("Crouch holds its forward clip"), CrouchHeld.Pose.SequenceIndex, 110);

	// A foreign held index gets no stickiness, since that clip is not in this set.
	const FStancePose CrossStance = EvaluateStancePose(Crouch, Tuning, 50.0f, 50.0f, /*Held*/ 10);
	TestEqual(TEXT("A foreign held index falls back to the range match"), CrossStance.Pose.SequenceIndex, 111);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassStanceHysteresisIsPerStanceTest,
	"System.Mass.Characters.Stance.HysteresisIsPerStance",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassStanceHysteresisIsPerStanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::Locomotion;

	// The baseline runs for crouching entities too, so each stance reads back only its own selection.
	FMassCharacterLocomotionStateFragment State;

	TestEqual(TEXT("Stand starts with no reference"),
		State.LastSelectedSequenceIndex[StandStanceIndex], int32(INDEX_NONE));
	TestEqual(TEXT("Crouch starts with no reference"),
		State.LastSelectedSequenceIndex[CrouchStanceIndex], int32(INDEX_NONE));

	// Each stance records into its own slot and cannot disturb the other.
	State.LastSelectedSequenceIndex[StandStanceIndex] = 10;
	State.LastSelectedSequenceIndex[CrouchStanceIndex] = 110;

	TestEqual(TEXT("Stand kept its own reference"), State.LastSelectedSequenceIndex[StandStanceIndex], 10);
	TestEqual(TEXT("Crouch kept its own reference"), State.LastSelectedSequenceIndex[CrouchStanceIndex], 110);

	// Writing stand again, as the baseline does every frame, must not touch crouch.
	State.LastSelectedSequenceIndex[StandStanceIndex] = 11;
	TestEqual(TEXT("Crouch survives a stand write"), State.LastSelectedSequenceIndex[CrouchStanceIndex], 110);

	TestTrue(TEXT("Both live stances have a slot"),
		StandStanceIndex < MaxCharacterStances && CrouchStanceIndex < MaxCharacterStances);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
