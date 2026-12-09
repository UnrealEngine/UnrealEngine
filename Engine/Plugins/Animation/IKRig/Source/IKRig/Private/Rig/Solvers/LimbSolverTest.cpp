// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Rig/Solvers/LimbSolver.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::IKRig::LimbSolverTest::Private
{
	// A three link limb (hip, knee, foot) laid out along -Z.
	//
	// The tests drive AnimationCore::SolveLimb rather than FLimbSolver::Solve, for two reasons.
	// It needs no skeleton and no transform array, and it takes the hinge rotation axis as a
	// vector. FLimbSolver::Solve derives that axis with FTransform::GetUnitAxis, which returns
	// the Z axis for EAxis::None, so the axis is never zero there. Passing it directly is the
	// only way to cover the branch that has no hinge axis at all.
	//
	// FLimbSolver::Solve also orients the limb towards the goal before it solves. This limb
	// already points at the goal, so that step would do nothing.
	struct FLimbSolverTestRig
	{
		static constexpr double HipZ = 100.0;
		static constexpr double KneeZ = 55.0;
		static constexpr double FootZ = 10.0;

		// Index 0 is the hip, index 1 the knee, index 2 the foot.
		TArray<FLimbLink> Links;
		float LimbLength = 0.0f;

		FVector HingeRotationAxis = FVector::ZeroVector;

		// Pull the foot well inside full extension, so the solver must bend the knee hard. Hip
		// to goal is 60 and the limb is 90 long, which puts the solved knee about 33.5 units off
		// the hip to foot line. A flip of the bend direction therefore moves the knee about 67
		// units in a single frame.
		const FVector BentGoalLocation = FVector(0.0, 0.0, 40.0);

		// The IK goal that the next solve reaches for.
		FVector GoalLocation = BentGoalLocation;

		FLimbSolverTestRig()
		{
			Links.Emplace(FVector(0.0, 0.0, HipZ), 0);
			Links.Emplace(FVector(0.0, 0.0, KneeZ), 1);
			Links.Emplace(FVector(0.0, 0.0, FootZ), 2);

			// FLimbSolver::Initialize measures the segments once, from the pose that exists at
			// rig setup. Solve only refreshes the link locations after that.
			for (int32 Index = 1; Index < Links.Num(); ++Index)
			{
				Links[Index].Length = static_cast<float>(FVector::Dist(Links[Index].Location, Links[Index - 1].Location));
				LimbLength += Links[Index].Length;
			}
		}

		// Run one frame and return the solved knee location. This resets the link locations, the
		// way FLimbSolver::Solve does, and leaves RealBendDir and BaseBendDir alone, because the
		// cached bend direction has to persist between frames.
		FVector SolveFrame(const FVector& KneeLocation, const FVector& FootLocation)
		{
			Links[0].Location = FVector(0.0, 0.0, HipZ);
			Links[1].Location = KneeLocation;
			Links[2].Location = FootLocation;

			AnimationCore::SolveLimb(
				Links,
				LimbLength,
				GoalLocation,
				0.01f,	// Precision
				12,		// MaxIterations
				HingeRotationAxis,
				false,	// bUseAngleLimit
				15.0f,	// MinRotationAngle
				0.7f,	// ReachStepAlpha
				true,	// bAveragePull
				0.5f);	// PullDistribution

			return Links[1].Location;
		}

		// Most tests only need to slide the knee sideways, in the XZ plane.
		FVector SolveFrame(double KneeOffsetX)
		{
			return SolveFrame(FVector(KneeOffsetX, 0.0, KneeZ), FVector(0.0, 0.0, FootZ));
		}

		FVector GetHipLocation() const { return Links[0].Location; }
		FVector GetFootLocation() const { return Links[2].Location; }

		// Distance from a solved knee to the hip to foot line. The hip and the foot both sit on
		// the Z axis in this rig, so the offset is the length of the XY part.
		static double GetKneeOffsetFromLegLine(const FVector& Knee)
		{
			return FVector(Knee.X, Knee.Y, 0.0).Size();
		}
	};

	// True when a pinned cvar really holds the value we asked for. ECVF_SetByTemp loses to
	// ECVF_SetByConsole, so a developer who typed the cvar into the console outranks the pin. Check
	// it, or the test asserts legacy behavior against the stable path, and the failure reads as a
	// solver regression rather than an environment problem.
	bool IsCVarPinnedTo(const TCHAR* InName, int32 InExpectedValue)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InName);
		return Variable != nullptr && Variable->GetInt() == InExpectedValue;
	}

	// The knee must stay on the side the animation established, and must not jump between
	// consecutive frames.
	void TestKneeIsStable(FAutomationTestBase& Test, const FVector& Knee1, const FVector& Knee2, const FVector& Knee3)
	{
		Test.TestTrue(TEXT("Knee holds the animated side on frame 1"), Knee1.X > 0.0);
		Test.TestTrue(TEXT("Knee holds the animated side on frame 2"), Knee2.X > 0.0);
		Test.TestTrue(TEXT("Knee holds the animated side on frame 3"), Knee3.X > 0.0);

		Test.TestLessThan(TEXT("Knee does not jump between frames 1 and 2"), FVector::Dist(Knee1, Knee2), 1.0);
		Test.TestLessThan(TEXT("Knee does not jump between frames 2 and 3"), FVector::Dist(Knee2, Knee3), 1.0);
	}
}

// The near straight offsets below are far smaller than any meaningful bend, so their sign carries
// no information. Before the bend direction fix, the solver read that sign directly and mirrored
// the knee across the limb on any frame where the input knee crossed the hip to foot line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_NearStraightLimbKeepsAnimatedKneeSide, "Animation.IKRig.LimbSolver.TwoBone.NearStraightLimbKeepsAnimatedKneeSide", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_NearStraightLimbKeepsAnimatedKneeSide::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	// Warm up with a genuinely bent limb, so the solver sees which side the animator bends to.
	Rig.SolveFrame(20.0);

	// Now straighten the limb and let the input knee cross the hip to foot line.
	const FVector KneeFrame1 = Rig.SolveFrame(0.02);
	const FVector KneeFrame2 = Rig.SolveFrame(-0.015);
	const FVector KneeFrame3 = Rig.SolveFrame(0.018);

	TestKneeIsStable(*this, KneeFrame1, KneeFrame2, KneeFrame3);

	return true;
}

// A configured hinge axis takes the other recovery path: it reorients the cached bend direction
// against the axis instead of re-projecting it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_NearStraightLimbKeepsAnimatedKneeSideWithHingeAxis, "Animation.IKRig.LimbSolver.TwoBone.NearStraightLimbKeepsAnimatedKneeSideWithHingeAxis", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_NearStraightLimbKeepsAnimatedKneeSideWithHingeAxis::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	// The limb bends in XZ, so the hinge is Y.
	Rig.HingeRotationAxis = FVector(0.0, 1.0, 0.0);

	Rig.SolveFrame(20.0);

	const FVector KneeFrame1 = Rig.SolveFrame(0.02);
	const FVector KneeFrame2 = Rig.SolveFrame(-0.015);
	const FVector KneeFrame3 = Rig.SolveFrame(0.018);

	TestKneeIsStable(*this, KneeFrame1, KneeFrame2, KneeFrame3);

	return true;
}

// A hinge axis that starts valid and later collapses onto the limb must fall back to re-projecting
// the cache, rather than silently reverting to the noisy measurement.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_HoldsKneeSideWhenHingeAxisBecomesDegenerate, "Animation.IKRig.LimbSolver.TwoBone.HoldsKneeSideWhenHingeAxisBecomesDegenerate", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_HoldsKneeSideWhenHingeAxisBecomesDegenerate::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	// Warm up with an axis perpendicular to the limb. The cross product with the limb direction
	// is well defined, so both the bend direction and its reference frame cache.
	Rig.HingeRotationAxis = FVector(0.0, -1.0, 0.0);
	Rig.SolveFrame(20.0);

	// Now swing the axis so that it runs down the limb. The cross product collapses and can no
	// longer reorient the cached direction.
	Rig.HingeRotationAxis = FVector(0.0, 0.0, 1.0);

	const FVector KneeFrame1 = Rig.SolveFrame(0.02);
	const FVector KneeFrame2 = Rig.SolveFrame(-0.015);
	const FVector KneeFrame3 = Rig.SolveFrame(0.018);

	TestKneeIsStable(*this, KneeFrame1, KneeFrame2, KneeFrame3);

	return true;
}

// The limb is near straight from the first frame, so the solver never sees a reliable bend
// direction. It must still choose one side and hold it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_NearStraightLimbIsStableWithoutABentPose, "Animation.IKRig.LimbSolver.TwoBone.NearStraightLimbIsStableWithoutABentPose", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_NearStraightLimbIsStableWithoutABentPose::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	const FVector KneeFrame1 = Rig.SolveFrame(0.02);
	const FVector KneeFrame2 = Rig.SolveFrame(-0.015);
	const FVector KneeFrame3 = Rig.SolveFrame(0.018);

	TestLessThan(TEXT("Knee does not jump between frames 1 and 2"), FVector::Dist(KneeFrame1, KneeFrame2), 1.0);
	TestLessThan(TEXT("Knee does not jump between frames 2 and 3"), FVector::Dist(KneeFrame2, KneeFrame3), 1.0);

	return true;
}

// A perfectly straight limb gives no bend direction at all, and there is no history to fall back
// on. The solver must still pick a side. If it leaves the direction at zero, the knee lands on the
// hip to foot line and the thigh shortens to 'a * Cos(C)', which is 30 units here instead of 45.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_PerfectlyStraightLimbKeepsBoneLengths, "Animation.IKRig.LimbSolver.TwoBone.PerfectlyStraightLimbKeepsBoneLengths", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_PerfectlyStraightLimbKeepsBoneLengths::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	const FVector KneeFrame1 = Rig.SolveFrame(0.0);
	const FVector KneeFrame2 = Rig.SolveFrame(0.0);

	const double ThighLength = FLimbSolverTestRig::HipZ - FLimbSolverTestRig::KneeZ;
	const double ShinLength = FLimbSolverTestRig::KneeZ - FLimbSolverTestRig::FootZ;

	TestNearlyEqual(TEXT("Thigh length is preserved"), FVector::Dist(KneeFrame1, Rig.GetHipLocation()), ThighLength, 0.01);
	TestNearlyEqual(TEXT("Shin length is preserved"), FVector::Dist(KneeFrame1, Rig.GetFootLocation()), ShinLength, 0.01);

	// A collapsed knee sits on the limb line. A bent one sits about 33.5 units off it.
	TestGreaterThan(TEXT("Knee is bent away from the limb line"), FLimbSolverTestRig::GetKneeOffsetFromLegLine(KneeFrame1), 30.0);

	// The solver seeds its cache with whichever side it chose, so the choice must not drift.
	TestLessThan(TEXT("Knee holds the same side on the next frame"), FVector::Dist(KneeFrame1, KneeFrame2), 0.01);

	return true;
}

// An animation may genuinely reverse the knee side. The bend direction then has to travel 180
// degrees, from the cached side to the measured one. A lerp between two opposed unit vectors
// cancels at a weight of 0.5, so it switches sides on one frame instead of travelling. Rotating
// about the limb travels instead, so the knee moves in step with the pose.
//
// The sweep below crosses that weight. A lerp jumps the knee about 67 units on a single 0.25 unit
// step. A rotation moves it about 4.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_KneeSideReversalIsContinuous, "Animation.IKRig.LimbSolver.TwoBone.KneeSideReversalIsContinuous", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_KneeSideReversalIsContinuous::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	// Sweep the input knee from a solid bend on one side, through straight, to a solid bend on the
	// other. The bend is reliable at both ends, so the cache holds +X for the whole crossing.
	constexpr double StartOffsetX = 8.0;
	constexpr double StepSize = 0.25;
	constexpr int32 StepCount = 64;

	FVector PreviousKnee = Rig.SolveFrame(StartOffsetX);
	double LargestStep = 0.0;

	for (int32 Step = 1; Step <= StepCount; ++Step)
	{
		const FVector Knee = Rig.SolveFrame(StartOffsetX - Step * StepSize);

		LargestStep = FMath::Max(LargestStep, FVector::Dist(PreviousKnee, Knee));
		PreviousKnee = Knee;
	}

	TestLessThan(TEXT("Knee moves in step with the pose across the reversal"), LargestStep, 10.0);

	// The knee still ends up on the side the animation asks for.
	TestTrue(TEXT("Knee finishes on the reversed side"), PreviousKnee.X < 0.0);

	return true;
}

// SolveTwoBoneIK places the knee at 'Hip + a * (HipToFootDir * Cos(C) + BendDir * Sin(C))'. That
// only keeps the thigh at length 'a' while BendDir is perpendicular to the limb. Reorienting the
// cached bend direction against the hinge axis does not guarantee it: the delta carries the hinge
// axis onto its current value, not the cached limb plane onto the current one.
//
// The pose below makes the two disagree. The knee bends along +Y, so the cached direction sits 90
// degrees away from the hinge frame. The limb then swings in the YZ plane while the hinge axis
// swings with it, which leaves the reorientation delta at identity even though the limb moved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_CachedBendDirStaysPerpendicularToTheLimb, "Animation.IKRig.LimbSolver.TwoBone.CachedBendDirStaysPerpendicularToTheLimb", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_CachedBendDirStaysPerpendicularToTheLimb::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	Rig.HingeRotationAxis = FVector(0.0, 1.0, 0.0);

	// Warm up with the knee bent along +Y, out of the plane the hinge axis implies.
	Rig.SolveFrame(FVector(0.0, 20.0, FLimbSolverTestRig::KneeZ), FVector(0.0, 0.0, FLimbSolverTestRig::FootZ));

	// Swing the goal into the YZ plane, and feed in a straight limb that already points at it, the
	// way FLimbSolver::Solve would after it orients the limb. Hip to goal is 60, the same as
	// before, so the knee bend angle does not change. The hinge axis rotates with the limb.
	Rig.GoalLocation = FVector(0.0, 48.0, 64.0);
	Rig.HingeRotationAxis = FVector(0.0, 0.6, 0.8);

	const FVector Knee = Rig.SolveFrame(FVector(0.0, 36.0, 73.0), FVector(0.0, 72.0, 46.0));
	const FVector Hip = Rig.GetHipLocation();
	const FVector Foot = Rig.GetFootLocation();

	// A cached direction that is 53 degrees off perpendicular stretches this thigh to about 60.
	const double ThighLength = FLimbSolverTestRig::HipZ - FLimbSolverTestRig::KneeZ;
	const double ShinLength = FLimbSolverTestRig::KneeZ - FLimbSolverTestRig::FootZ;

	TestNearlyEqual(TEXT("Thigh length is preserved"), FVector::Dist(Knee, Hip), ThighLength, 0.01);
	TestNearlyEqual(TEXT("Shin length is preserved"), FVector::Dist(Knee, Foot), ShinLength, 0.01);

	return true;
}

// Prove that the rollback switch reaches the legacy path, so that it is a real escape hatch and
// not a dead cvar. The legacy path mirrors the knee to the far side of the limb.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_LegacyBendDirCVarRestoresTheOldBehavior, "Animation.IKRig.LimbSolver.TwoBone.LegacyBendDirCVarRestoresTheOldBehavior", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_LegacyBendDirCVarRestoresTheOldBehavior::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	const FScopedCVar<int32> ScopedLegacy(TEXT("a.IKRig.LimbSolver.StableBendDir"), 0);
	if (!TestTrue(TEXT("a.IKRig.LimbSolver.StableBendDir is pinned to 0"),
		IsCVarPinnedTo(TEXT("a.IKRig.LimbSolver.StableBendDir"), 0)))
	{
		return false;
	}

	FLimbSolverTestRig Rig;

	// The legacy path only caches a bend direction when a hinge axis is configured.
	Rig.HingeRotationAxis = FVector(0.0, 1.0, 0.0);

	Rig.SolveFrame(20.0);

	const FVector KneeFrame1 = Rig.SolveFrame(0.02);
	const FVector KneeFrame2 = Rig.SolveFrame(-0.015);

	TestTrue(TEXT("Legacy path starts on the animated side"), KneeFrame1.X > 0.0);
	TestTrue(TEXT("Legacy path mirrors the knee when the input knee crosses the limb line"), KneeFrame2.X < 0.0);
	TestGreaterThan(TEXT("Legacy path moves the knee across the limb"), FVector::Dist(KneeFrame1, KneeFrame2), 60.0);

	return true;
}

// Guard the normal solve, so that the stability work above cannot silently break it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimbSolverTwoBone_BentLimbReachesGoal, "Animation.IKRig.LimbSolver.TwoBone.BentLimbReachesGoal", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FLimbSolverTwoBone_BentLimbReachesGoal::RunTest(const FString& Parameters)
{
	using namespace UE::IKRig::LimbSolverTest::Private;

	FLimbSolverTestRig Rig;

	const FVector Knee = Rig.SolveFrame(20.0);

	TestNearlyEqual(TEXT("Foot lands on the goal"), Rig.GetFootLocation(), Rig.BentGoalLocation, 0.01f);
	TestTrue(TEXT("Knee stays on the animated side"), Knee.X > 0.0);

	// The solver enforces the lengths measured at setup, not the ones in the incoming pose.
	const double ThighLength = FLimbSolverTestRig::HipZ - FLimbSolverTestRig::KneeZ;
	const double ShinLength = FLimbSolverTestRig::KneeZ - FLimbSolverTestRig::FootZ;

	TestNearlyEqual(TEXT("Thigh length is preserved"), FVector::Dist(Knee, Rig.GetHipLocation()), ThighLength, 0.01);
	TestNearlyEqual(TEXT("Shin length is preserved"), FVector::Dist(Knee, Rig.GetFootLocation()), ShinLength, 0.01);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
