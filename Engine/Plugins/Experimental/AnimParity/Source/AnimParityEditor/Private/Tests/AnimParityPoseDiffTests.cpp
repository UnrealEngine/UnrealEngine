// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityPoseDiff.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AnimParity::Tests
{
	constexpr float Tolerance = 1.e-3f;

	// Distance between neighboring bones of the test chain, and from the middle bone to the child's X marker.
	constexpr double BoneSpacingCm = 10.0;
	constexpr double ChildMarkerArmCm = BoneSpacingCm + UE::AnimParity::MarkerDistanceCm;

	// Three bones in a line along X, 10 cm apart, in component space.
	TArray<FTransform> MakeChain()
	{
		return { FTransform::Identity, FTransform(FVector(BoneSpacingCm, 0.0, 0.0)), FTransform(FVector(2.0 * BoneSpacingCm, 0.0, 0.0)) };
	}

	// The chain with a local rotation about Z on the middle bone, carried down to its child.
	TArray<FTransform> MakeChainWithMiddleRotation(double InAngleDegrees)
	{
		const FQuat Rotation(FVector::UpVector, FMath::DegreesToRadians(InAngleDegrees));
		const FTransform Middle(Rotation, FVector(BoneSpacingCm, 0.0, 0.0));
		const FTransform Child = FTransform(FVector(BoneSpacingCm, 0.0, 0.0)) * Middle;
		return { FTransform::Identity, Middle, Child };
	}

	// Parents of the test chain: root, then each bone parented to the previous one.
	const TArray<int32> ChainParents = { INDEX_NONE, 0, 1 };

	float ChordLength(double InRadius, double InAngleDegrees)
	{
		return static_cast<float>(2.0 * InRadius * FMath::Sin(FMath::DegreesToRadians(InAngleDegrees) * 0.5));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffIdenticalTest, "System.Animation.AnimParity.PoseDiff.IdenticalPosesReadZero",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffIdenticalTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;

	const int32 RandomSeed = 1234;
	const int32 BoneCount = 64;
	FRandomStream Random(RandomSeed);
	TArray<FTransform> Pose;
	for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
	{
		Pose.Add(FTransform(FQuat(Random.GetUnitVector(), Random.FRandRange(-UE_PI, UE_PI)), Random.GetUnitVector() * Random.FRandRange(0.0f, 100.0f)));
	}

	FPoseDivergence Divergence;
	ComparePoses(Pose, Pose, {}, Divergence);

	TestEqual(TEXT("Bones compared"), Divergence.Bones.Num(), BoneCount);
	TestEqual(TEXT("Max marker error"), Divergence.MaxMarkerErrorCm, 0.0f);
	TestEqual(TEXT("Mean marker error"), Divergence.MeanMarkerErrorCm, 0.0f);
	TestEqual(TEXT("Max rotation error"), Divergence.MaxRotationErrorDegrees, 0.0f);
	TestEqual(TEXT("Worst marker bone"), Divergence.WorstMarkerBone, static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("Bone count mismatch"), Divergence.bBoneCountMismatch);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffRotationTest, "System.Animation.AnimParity.PoseDiff.BoneRotationMeasured",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffRotationTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	const double AngleDegrees = 15.0;
	FPoseDivergence Divergence;
	ComparePoses(MakeChain(), MakeChainWithMiddleRotation(AngleDegrees), {}, Divergence);

	const FBoneDivergence& Root = Divergence.Bones[0];
	const FBoneDivergence& Middle = Divergence.Bones[1];
	const FBoneDivergence& Child = Divergence.Bones[2];

	TestEqual(TEXT("Root rotation"), Root.RotationErrorDegrees, 0.0f, Tolerance);
	TestEqual(TEXT("Root marker"), Root.MarkerErrorCm, 0.0f, Tolerance);

	TestEqual(TEXT("Middle rotation"), Middle.RotationErrorDegrees, static_cast<float>(AngleDegrees), Tolerance);
	TestEqual(TEXT("Middle translation"), Middle.TranslationErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Middle marker"), Middle.MarkerErrorCm, ChordLength(MarkerDistanceCm, AngleDegrees), Tolerance);

	TestEqual(TEXT("Child rotation"), Child.RotationErrorDegrees, static_cast<float>(AngleDegrees), Tolerance);
	TestEqual(TEXT("Child translation"), Child.TranslationErrorCm, ChordLength(BoneSpacingCm, AngleDegrees), Tolerance);
	TestEqual(TEXT("Child marker"), Child.MarkerErrorCm, ChordLength(ChildMarkerArmCm, AngleDegrees), Tolerance);

	TestEqual(TEXT("Worst marker bone"), Divergence.WorstMarkerBone, 2);
	TestEqual(TEXT("Max marker error"), Divergence.MaxMarkerErrorCm, ChordLength(ChildMarkerArmCm, AngleDegrees), Tolerance);
	const float ExpectedMean = (ChordLength(MarkerDistanceCm, AngleDegrees) + ChordLength(ChildMarkerArmCm, AngleDegrees)) / 3.0f;
	TestEqual(TEXT("Mean marker error"), Divergence.MeanMarkerErrorCm, ExpectedMean, Tolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffRootDeltaTest, "System.Animation.AnimParity.PoseDiff.RootDeltaMeasured",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffRootDeltaTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	const double TurnDegrees = 10.0;
	const FTransform BaselineRoot(FVector(5.0, 0.0, 0.0));
	const FTransform CandidateRoot(FQuat(FVector::UpVector, FMath::DegreesToRadians(TurnDegrees)), FVector(5.0, 2.0, 0.0));

	FPoseDivergence Divergence;
	CompareRootDelta(FTransform::Identity, BaselineRoot, FTransform::Identity, CandidateRoot, Divergence);

	TestEqual(TEXT("Root delta translation"), Divergence.RootDeltaTranslationErrorCm, 2.0f, Tolerance);
	TestEqual(TEXT("Root delta rotation"), Divergence.RootDeltaRotationErrorDegrees, static_cast<float>(TurnDegrees), Tolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffBoneCountTest, "System.Animation.AnimParity.PoseDiff.BoneCountMismatchFlagged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffBoneCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	TArray<FTransform> ShortChain = MakeChain();
	ShortChain.Pop();

	FPoseDivergence Divergence;
	ComparePoses(MakeChain(), ShortChain, {}, Divergence);

	TestTrue(TEXT("Bone count mismatch"), Divergence.bBoneCountMismatch);
	TestEqual(TEXT("Bones compared"), Divergence.Bones.Num(), 2);
	TestEqual(TEXT("Max marker error"), Divergence.MaxMarkerErrorCm, 0.0f, Tolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffRootOnlyTest, "System.Animation.AnimParity.PoseDiff.RootOnlyDifferenceStaysAtRoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffRootOnlyTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	// The Candidate is the Baseline chain moved and turned as a whole at the root.
	const double TurnDegrees = 20.0;
	const FTransform RootOffset(FQuat(FVector::UpVector, FMath::DegreesToRadians(TurnDegrees)), FVector(0.0, 5.0, 0.0));
	TArray<FTransform> Candidate = MakeChain();
	for (FTransform& Bone : Candidate)
	{
		Bone = Bone * RootOffset;
	}

	FPoseDivergence Divergence;
	ComparePoses(MakeChain(), Candidate, ChainParents, Divergence);

	TestTrue(TEXT("Local space measured"), Divergence.bHasLocalSpace);
	TestTrue(TEXT("Component error on the child"), Divergence.Bones[2].MarkerErrorCm > 1.0f);
	TestEqual(TEXT("Local error on the middle bone"), Divergence.Bones[1].LocalMarkerErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Local error on the child"), Divergence.Bones[2].LocalMarkerErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Worst local bone"), Divergence.WorstLocalMarkerBone, 0);
	TestEqual(TEXT("Max root-relative error"), Divergence.MaxRootRelativeMarkerErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Root offset translation"), Divergence.RootOffsetTranslationCm, 5.0f, Tolerance);
	TestEqual(TEXT("Root offset rotation"), Divergence.RootOffsetRotationDegrees, static_cast<float>(TurnDegrees), Tolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffLocalSourceTest, "System.Animation.AnimParity.PoseDiff.LocalErrorFindsWhereDifferenceStarts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffLocalSourceTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	const double AngleDegrees = 15.0;
	FPoseDivergence Divergence;
	ComparePoses(MakeChain(), MakeChainWithMiddleRotation(AngleDegrees), ChainParents, Divergence);

	TestEqual(TEXT("Local error on the root"), Divergence.Bones[0].LocalMarkerErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Local rotation on the middle bone"), Divergence.Bones[1].LocalRotationErrorDegrees, static_cast<float>(AngleDegrees), Tolerance);
	TestEqual(TEXT("Local error on the child"), Divergence.Bones[2].LocalMarkerErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Worst local bone"), Divergence.WorstLocalMarkerBone, 1);
	TestEqual(TEXT("Worst component bone"), Divergence.WorstMarkerBone, 2);
	TestEqual(TEXT("Root-relative error on the child"), Divergence.Bones[2].RootRelativeMarkerErrorCm, Divergence.Bones[2].MarkerErrorCm, Tolerance);
	TestEqual(TEXT("Root offset translation"), Divergence.RootOffsetTranslationCm, 0.0f, Tolerance);

	TArray<int32> SourceBones;
	FindSourceBones(Divergence, SourceBones);
	TestEqual(TEXT("Source bone count"), SourceBones.Num(), 1);
	TestTrue(TEXT("Source bone is the middle bone"), SourceBones.Num() == 1 && SourceBones[0] == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffNoParentsTest, "System.Animation.AnimParity.PoseDiff.LocalSpaceNeedsParents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffNoParentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	const double AngleDegrees = 15.0;
	const TArray<int32> TooFewParents = { INDEX_NONE, 0 };
	FPoseDivergence Divergence;
	ComparePoses(MakeChain(), MakeChainWithMiddleRotation(AngleDegrees), TooFewParents, Divergence);

	TestFalse(TEXT("Local space measured"), Divergence.bHasLocalSpace);
	TestEqual(TEXT("Max local error"), Divergence.MaxLocalMarkerErrorCm, 0.0f);
	TestTrue(TEXT("Component error still measured"), Divergence.MaxMarkerErrorCm > 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityPoseDiffNaNTest, "System.Animation.AnimParity.PoseDiff.NaNPoseLeftUnmeasured",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityPoseDiffNaNTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	TArray<FTransform> NaNChain = MakeChain();
	NaNChain[1].SetTranslation(FVector(std::numeric_limits<double>::quiet_NaN()));
	FPoseDivergence Divergence;
	ComparePoses(MakeChain(), NaNChain, ChainParents, Divergence);

	TestTrue(TEXT("NaN flagged"), Divergence.bHasNaN);
	TestEqual(TEXT("Bones compared"), Divergence.Bones.Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
