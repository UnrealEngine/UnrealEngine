// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceRuleCases.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/BlendProfile.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/MirrorDataTable.h"
#include "Animation/Skeleton.h"
#include "AnimationValidationTestFixtures.h"
#include "AnimationValidationTestHelpers.h"
#include "BlendSpace.catalogue.h"
#include "BlendSpace1D.catalogue.h"
#include "TestHandles/AnimSequenceTestHandle.h"
#include "TestHandles/MirrorDataTableTestHandle.h"
#include "TestHandles/SkeletonTestHandle.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include <limits>

namespace UE::AnimationValidation::Tests::BlendSpace
{
	// The rule constants the build generates from the two catalogues; a case names its rule by constant, so a typo stops compiling
	using namespace UE::AnimationValidation::Rules;

	/**
	 * The cases follow the validator's rule groups (samples, axes, layout, smoothing, mirroring, sync) and, within a group, the order the validator checks them in.
	 * The comment on a case says what the engine does with the state and what the validator surfaces; the level itself is the catalogue's.
	 */
	const TArray<FRuleCase>& GetRuleCases()
	{
		static const TArray<FRuleCase> Cases = []()
		{
			TArray<FRuleCase> Table;

			// The clean state of the family: two sequences sampled at 0 and 100 validate without a finding on every class
			VALID_ASSET_CASE(TwoSampleBlendSpace, [](FFixture& F)
			{
				FixtureTypes::SetupTwoSampleBlendSpace(F);
				return true;
			});

			// Samples
			{
				// An empty blend space is surfaced as info
				RULE_CASE(BlendSpace_0001, NoSamples, [](FFixture& F)
				{
					FixtureTypes::SetupEmptyBlendSpace(F);
					return true;
				});
				// One sample over the budget of 128 is surfaced as info
				RULE_CASE(BlendSpace_0002, SamplesAboveBudget, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples().Empty();
					for (int32 Index = 0; Index < 129; ++Index)
					{
						F.BlendSpace.AppendSample(Index % 2 == 0 ? Sequences.SequenceA : Sequences.SequenceB, FVector(Index * 100.0 / 128.0, 0.0, 0.0));
					}
					F.BlendSpace.Rebuild();
					return true;
				});
				// Exactly the budget of 128 samples is accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0002, SamplesAtBudget, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples().Empty();
					for (int32 Index = 0; Index < 128; ++Index)
					{
						F.BlendSpace.AppendSample(Index % 2 == 0 ? Sequences.SequenceA : Sequences.SequenceB, FVector(Index * 100.0 / 127.0, 0.0, 0.0));
					}
					F.BlendSpace.Rebuild();
					return true;
				});
				// A sample position outside the axis ranges is refused
				RULE_CASE(BlendSpace_0003, PositionOutOfRange, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].SampleValue = FVector(500.0, 0.0, 0.0);
					return true;
				});
				// A NaN sample position compares as inside every range and is refused by name
				RULE_CASE(BlendSpace_0003, NaNPosition, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].SampleValue = FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0);
					return true;
				});
				// Two samples at one position are refused
				RULE_CASE(BlendSpace_0004, DuplicatePosition, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].SampleValue = F.BlendSpace.Samples()[0].SampleValue;
					return true;
				});
				// The same pair in grid mode is refused as well: the engine drops the duplicate on load whatever the interpolation (0026 is for the pair the engine keeps but the grid lookup cannot tell apart)
				RULE_CASE(BlendSpace_0004, DuplicatePositionInGridMode, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].SampleValue = F.BlendSpace.Samples()[0].SampleValue;
					F.BlendSpace.UseGridInterpolation();
					return true;
				});
				// Two samples a tenth of a unit apart are accepted: the engine's own threshold for one position is far tighter
				RULE_CASE_NOT_REPORTED(BlendSpace_0004, PairWithTriangulation, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, F.BlendSpace.Samples()[0].SampleValue + FVector(0.1, 0.0, 0.0));
					F.BlendSpace.Rebuild();
					return true;
				});
				// A sample value on an axis the class does not show is dead data the engine never reads, surfaced as info
				RULE_CASE(BlendSpace_0005, SampleOffHiddenAxis, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].SampleValue.Z = 5.0;
					return true;
				});
				// A sample RateScale outside the editor's clamp is surfaced as a warning
				RULE_CASE(BlendSpace_0011, RateScaleAboveClamp, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].RateScale = 100.0f;
					return true;
				});
				// A zero rate on a single-frame sample is accepted: the sample never advances, so the rate is never read
				RULE_CASE_NOT_REPORTED(BlendSpace_0011, ZeroRateOnSingleFrame, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 0;
					F.BlendSpace.Samples()[0].RateScale = 0.0f;
					return true;
				});
				// A zero rate on a sequence without a play length is accepted for the same reason
				RULE_CASE_NOT_REPORTED(BlendSpace_0011, ZeroRateOnEmptySequence, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].Animation = F.Add<UAnimSequence>(TEXT("Seq_Pose"), F.BlendSpace->GetSkeleton(), 1).CachedLength(0.0f);
					F.BlendSpace.Samples()[0].RateScale = 0.0f;
					return true;
				});
				// A sample held on its first frame by a zero RateScale is surfaced as info
				RULE_CASE(BlendSpace_0012, ZeroSampleRate, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].RateScale = 0.0f;
					return true;
				});
				// The sequence's own zero rate holds the sample the same way and is surfaced as info
				RULE_CASE(BlendSpace_0012, ZeroSequenceRate, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA->RateScale = 0.0f;
					return true;
				});
				// A zero rate next to single-frame blending is accepted: the hold is already stated
				RULE_CASE_NOT_REPORTED(BlendSpace_0012, ZeroRateWithSingleFrame, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 0;
					F.BlendSpace.Samples()[0].RateScale = 0.0f;
					return true;
				});
				// A rate scale on a single-frame sample is never read, surfaced as info
				RULE_CASE(BlendSpace_0006, SingleFrameRateScale, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 0;
					F.BlendSpace.Samples()[0].RateScale = 2.0f;
					return true;
				});
				// The same rate scale on a sample that plays is read and accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0006, RateScaleOnPlayingSample, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].RateScale = 2.0f;
					return true;
				});
				// A frame index on a sample that plays is never read, surfaced as info
				RULE_CASE(BlendSpace_0007, FrameIndexWithoutSingleFrame, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].FrameIndexToSample = 1;
					return true;
				});
				// The same frame index on a single-frame sample is read and accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0007, FrameIndexOnSingleFrame, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 1;
					return true;
				});
				// A nullptr sample animation is refused
				RULE_CASE(BlendSpace_0008, SampleWithoutAnimation, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].Animation = nullptr;
					return true;
				});
				// A single-frame index past the animation's last frame is refused
				RULE_CASE(BlendSpace_0009, FrameIndexPastEnd, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[1].FrameIndexToSample = 9999;
					return true;
				});
				// A negative single-frame index is refused as well
				RULE_CASE(BlendSpace_0009, FrameIndexBeforeStart, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[1].FrameIndexToSample = -1;
					return true;
				});
				// The frame count itself is the last index the engine accepts (its bound is inclusive)
				RULE_CASE_NOT_REPORTED(BlendSpace_0009, FrameIndexAtFrameCount, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FBlendSample& Sample = F.BlendSpace.Samples()[1];
					Sample.bUseSingleFrameForBlending = true;
					Sample.FrameIndexToSample = Sample.Animation->GetDataModelInterface()->GetNumberOfFrames();
					return true;
				});
				// A sample animation without a skeleton is refused
				RULE_CASE(BlendSpace_0101, SampleAnimationWithoutSkeleton, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceB->SetSkeleton(nullptr);
					return true;
				});
				// A sample animation on an incompatible skeleton is surfaced as a warning
				RULE_CASE(BlendSpace_0102, SampleOnForeignSkeleton, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					F.BlendSpace.Samples()[1].Animation = F.Add<UAnimSequence>(TEXT("Seq_Other"), Other);
					return true;
				});
				// Compatibility declared by the blend space's skeleton is accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0102, ForeignSkeletonCompatibleFromOwn, [](FFixture& F)
				{
					FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					F.BlendSpace->GetSkeleton()->AddCompatibleSkeleton(Other);
					F.BlendSpace.Samples()[1].Animation = F.Add<UAnimSequence>(TEXT("Seq_Other"), Other);
					return true;
				});
				// Compatibility declared by the animation's skeleton is accepted as well; the editor-wide preference plays no part
				RULE_CASE_NOT_REPORTED(BlendSpace_0102, ForeignSkeletonCompatibleFromForeign, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					Other->AddCompatibleSkeleton(F.BlendSpace->GetSkeleton());
					F.BlendSpace.Samples()[1].Animation = F.Add<UAnimSequence>(TEXT("Seq_Other"), Other);
					return true;
				});
				// A sample animation on a compatible but different skeleton is surfaced as info
				RULE_CASE(BlendSpace_0103, SampleOnCompatibleSkeleton, [](FFixture& F)
				{
					FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					F.BlendSpace->GetSkeleton()->AddCompatibleSkeleton(Other);
					F.BlendSpace.Samples()[1].Animation = F.Add<UAnimSequence>(TEXT("Seq_Other"), Other);
					return true;
				});
				// An additive sample animation (of whatever type the sample already has) pointing at a missing base pose is refused
				RULE_CASE(BlendSpace_0104, AdditiveWithoutBasePose, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					if (Sequences.SequenceB->AdditiveAnimType == AAT_None)
					{
						Sequences.SequenceB->AdditiveAnimType = AAT_LocalSpaceBase;
					}
					Sequences.SequenceB->RefPoseType = ABPT_AnimFrame;
					Sequences.SequenceB->RefPoseSeq = nullptr;
					return true;
				});
				// A local-space additive on the reference pose has a valid base and is accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0104, AdditiveOnRefPose, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceB->AdditiveAnimType = AAT_LocalSpaceBase;
					Sequences.SequenceB->RefPoseType = ABPT_RefPose;
					return true;
				});
				// A sample animation without a play length is refused; the data controller refuses zero frames, so the cached length is zeroed the way a legacy or corrupt asset carries it
				RULE_CASE(BlendSpace_0105, SampleWithoutPlayLength, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].Animation = F.Add<UAnimSequence>(TEXT("Seq_Empty"), F.BlendSpace->GetSkeleton(), 1).CachedLength(0.0f);
					return true;
				});
				// A sequence RateScale that multiplies the sample rate past the clamp is surfaced as a warning
				RULE_CASE(BlendSpace_0106, SequenceRateAboveClamp, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA->RateScale = 100.0f;
					return true;
				});
				// The sequence rate on a sample that samples one frame is accepted: never read
				RULE_CASE_NOT_REPORTED(BlendSpace_0106, SequenceRateOnSingleFrame, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA->RateScale = 100.0f;
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 0;
					return true;
				});
				// Samples of mixed additive types are refused
				RULE_CASE(BlendSpace_0013, MixedAdditiveTypes, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceB->AdditiveAnimType = AAT_LocalSpaceBase;
					Sequences.SequenceB->RefPoseType = ABPT_RefPose;
					return true;
				});
				// A non-additive sample on an aim offset is refused: a scripted set can hand it one, the editor path cannot; on the other classes it is the valid default
				RULE_CASE(BlendSpace_0010, NonAdditiveSample, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceB->AdditiveAnimType = AAT_None;
					return true;
				});
			}

			// Axes
			{
				// Zero grid divisions is refused
				RULE_CASE(BlendSpace_0014, ZeroGridDivisions, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).GridNum = 0;
					return true;
				});
				// Grid divisions above the engine bound are refused; the editor clamps at the cap (ClampMax), a scripted write stores a value above it
				RULE_CASE(BlendSpace_0015, GridDivisionsAboveBound, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).GridNum = FBlendParameter::MaxGridNum + 1;
					return true;
				});
				// Grid divisions above the budget while interpolating on the grid are surfaced as a warning: the grid costs memory and the editor draws it unusably dense
				RULE_CASE(BlendSpace_0016, GridDivisionsAboveBudget, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).GridNum = 65;
					F.BlendSpace.UseGridInterpolation();
					return true;
				});
				// Grid divisions at the budget are accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0016, GridDivisionsAtBudget, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).GridNum = 64;
					F.BlendSpace.UseGridInterpolation();
					return true;
				});
				// Grid divisions above the budget with triangulation are accepted: no grid is built
				RULE_CASE_NOT_REPORTED(BlendSpace_0016, DivisionsAboveBudgetWithTriangulation, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).GridNum = 65;
					return true;
				});
				// A NaN axis bound is refused; reachable only through a scripted write, the editor never stores one
				RULE_CASE(BlendSpace_0017, NaNBound, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).Min = std::numeric_limits<float>::quiet_NaN();
					return true;
				});
				// Finite bounds whose distance overflows a float are refused: an infinite grid step
				RULE_CASE(BlendSpace_0017, OverflowingWidth, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).Min = -3.0e38f;
					F.BlendSpace.Axis(0).Max = 3.0e38f;
					return true;
				});
				// An axis with Max at Min is refused
				RULE_CASE(BlendSpace_0018, CollapsedRange, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).Max = F.BlendSpace.Axis(0).Min;
					return true;
				});
				// A grid step below the float spacing of the bounds is refused: Max above Min (0018 silent) but a step of 1/64 against a spacing of 8 at this magnitude
				RULE_CASE(BlendSpace_0019, StepBelowFloatPrecision, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).Min = 1.0e8f;
					F.BlendSpace.Axis(0).Max = 1.0e8f + 16.0f;
					F.BlendSpace.Axis(0).GridNum = FBlendParameter::MaxGridNum;
					return true;
				});
				// An axis width of 1000 at a magnitude of 1e8 leaves few distinct inputs and is surfaced as a warning
				RULE_CASE(BlendSpace_0020, WidthBelowPrecision, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).Min = 1.0e8f;
					F.BlendSpace.Axis(0).Max = 1.0e8f + 1000.0f;
					return true;
				});
				// An axis width below 1e-6 is surfaced as a warning
				RULE_CASE(BlendSpace_0020, WidthBelowMinimum, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).Min = 0.0f;
					F.BlendSpace.Axis(0).Max = 1.0e-7f;
					return true;
				});
				// A sample off the grid of a snapping axis, which the engine's snap would move on load, is refused
				RULE_CASE(BlendSpace_0021, SampleOffSnapGrid, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).bSnapToGrid = true;
					F.BlendSpace.Samples()[1].SampleValue.X = 33.3;
					return true;
				});
				// A sample at 1 on a snapping axis is accepted: its grid point 0 already holds a sample, so the engine's snap leaves it where it is
				RULE_CASE_NOT_REPORTED(BlendSpace_0021, SampleTheSnapLeaves, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).bSnapToGrid = true;
					F.BlendSpace.AppendSample(Sequences.SequenceA, FVector(1.0, 0.0, 0.0));
					F.BlendSpace.Rebuild();
					return true;
				});
				/**
				 * Each class has its own scaling control: a 1D blend space reads bScaleAnimation, the others AxisToScaleAnimation.
				 * Scaling along a wrapping axis without smoothing is surfaced as a warning; along a clamped axis it extrapolates past the range whatever the smoothing (a walk/jog space with Scale Animation on relies on it) and is accepted.
				 */
				RULE_CASE(BlendSpace_0022, ScalingOnWrappingAxisWithoutSmoothing, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					if (UBlendSpace1D* BlendSpace1D = Cast<UBlendSpace1D>(F.BlendSpace.Get()))
					{
						BlendSpace1D->bScaleAnimation = true;
					}
					else
					{
						F.BlendSpace.AxisToScaleAnimation() = BSA_X;
					}
					F.BlendSpace.Axis(0).bWrapInput = true;
					return true;
				});
				RULE_CASE_NOT_REPORTED(BlendSpace_0022, ScalingOnClampedAxis, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					if (UBlendSpace1D* BlendSpace1D = Cast<UBlendSpace1D>(F.BlendSpace.Get()))
					{
						BlendSpace1D->bScaleAnimation = true;
					}
					else
					{
						F.BlendSpace.AxisToScaleAnimation() = BSA_X;
					}
					return true;
				});
			}

			// Layout
			{
				// Three samples on the diagonal of a 2D blend space are refused: no triangle, so only the first two ever play
				RULE_CASE(BlendSpace_0023, CollinearSamples, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].SampleValue = FVector(100.0, 100.0, 0.0);
					F.BlendSpace.AppendSample(Sequences.SequenceA, FVector(50.0, 50.0, 0.0));
					F.BlendSpace.Rebuild();
					return true;
				});
				// Three samples along the X axis are accepted: the engine drops the unused dimension and blends them as a line
				RULE_CASE_NOT_REPORTED(BlendSpace_0023, SamplesAlongAnAxis, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, FVector(50.0, 0.0, 0.0));
					F.BlendSpace.Rebuild();
					return true;
				});
				// A sample no grid element weights is refused: a one-cell grid with a sample at 30 weights the end samples only
				RULE_CASE(BlendSpace_0024, SampleStrandedByGrid, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).GridNum = 1;
					F.BlendSpace.AppendSample(Sequences.SequenceA, FVector(30.0, 0.0, 0.0));
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				// Samples one grid step apart under grid interpolation are accepted: every sample sits on a grid point the elements weight
				RULE_CASE_NOT_REPORTED(BlendSpace_0024, PairOneStepApart, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, F.BlendSpace.Samples()[0].SampleValue + FVector(F.BlendSpace.Axis(0).GetGridSize(), 0.0, 0.0));
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				// A sample between grid points under grid interpolation (step 25, sample at 30) is surfaced as a warning
				RULE_CASE(BlendSpace_0025, SampleBetweenGridPoints, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, FVector(30.0, 0.0, 0.0));
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				/**
				 * Every sample sharing one off-grid X while Y varies on grid points is accepted: the engine drops X from its dimension indices and the lookup never reads it.
				 * A 1D class has no second axis to vary along, so the case is skipped there.
				 */
				RULE_CASE_NOT_REPORTED(BlendSpace_0025, SharedOffGridValueOnDroppedAxis, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					if (F.BlendSpace.Is1D())
					{
						return false;
					}
					F.BlendSpace.Samples()[0].SampleValue = FVector(30.0, 0.0, 0.0);
					F.BlendSpace.Samples()[1].SampleValue = FVector(30.0, 100.0, 0.0);
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				// Two samples a tenth of a unit apart (step 25) under grid interpolation compete for one grid point and are refused
				RULE_CASE(BlendSpace_0026, PairSharesGridPoint, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, F.BlendSpace.Samples()[0].SampleValue + FVector(0.1, 0.0, 0.0));
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				// The same pair with triangulation is accepted: the engine's own threshold is the only minimum there, and 0.1 clears it
				RULE_CASE_NOT_REPORTED(BlendSpace_0026, PairWithTriangulation, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, F.BlendSpace.Samples()[0].SampleValue + FVector(0.1, 0.0, 0.0));
					F.BlendSpace.Rebuild();
					return true;
				});
				// Two samples exactly one grid step apart in grid mode are accepted: each owns its grid point
				RULE_CASE_NOT_REPORTED(BlendSpace_0026, PairOneStepApart, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, F.BlendSpace.Samples()[0].SampleValue + FVector(F.BlendSpace.Axis(0).GetGridSize(), 0.0, 0.0));
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				// A coinciding pair in grid mode is accepted by 0026: it is 0004's (the engine drops it on load) and 0026 reads the valid samples, which leave it out
				RULE_CASE_NOT_REPORTED(BlendSpace_0026, CoincidingPair, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[1].SampleValue = F.BlendSpace.Samples()[0].SampleValue;
					F.BlendSpace.UseGridInterpolation();
					return true;
				});
				// A pair closer than a step (15 of 25) but on either side of the midpoint is accepted: each sample has its own nearest grid point
				RULE_CASE_NOT_REPORTED(BlendSpace_0026, PairOnEitherSideOfMidpoint, [](FFixture& F)
				{
					FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AppendSample(Sequences.SequenceA, F.BlendSpace.Samples()[0].SampleValue + FVector(15.0, 0.0, 0.0));
					F.BlendSpace.UseGridInterpolation();
					F.BlendSpace.Rebuild();
					return true;
				});
				// A wrapping axis with different animations at its ends is surfaced as a warning: the loop does not close
				RULE_CASE(BlendSpace_0027, DifferentAnimationsAtEnds, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).bWrapInput = true;
					return true;
				});
				// A wrapping axis with nothing at either end is surfaced as a warning, the second wording of the rule
				RULE_CASE(BlendSpace_0027, NothingAtEitherEnd, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).bWrapInput = true;
					F.BlendSpace.Samples()[0].SampleValue = FVector(25.0, 0.0, 0.0);
					F.BlendSpace.Samples()[1].SampleValue = FVector(75.0, 0.0, 0.0);
					return true;
				});
				// The same animation at both ends of a wrapping axis is accepted: the loop closes
				RULE_CASE_NOT_REPORTED(BlendSpace_0027, SameAnimationAtBothEnds, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).bWrapInput = true;
					F.BlendSpace.Samples()[1].Animation = F.BlendSpace.Samples()[0].Animation;
					return true;
				});
				// The same animation at both ends, mirrored at one end only, is surfaced as a warning: the loop jumps between the pose and its mirror
				RULE_CASE(BlendSpace_0027, MirroredAtOneEndOnly, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Axis(0).bWrapInput = true;
					F.BlendSpace.Samples()[1].Animation = F.BlendSpace.Samples()[0].Animation;
					F.BlendSpace.Samples()[1].bMirror = true;
					F.BlendSpace->MirrorDataTable = F.Add<UMirrorDataTable>(TEXT("MDT_Fixture"), F.BlendSpace->GetSkeleton());
					return true;
				});
			}

			// Smoothing
			{
				// Two per-bone overrides for one bone are surfaced as a warning
				RULE_CASE(BlendSpace_0028, OverrideBoneRepeated, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FPerBoneInterpolation Override;
					Override.BoneReference.BoneName = FName("root");
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					return true;
				});
				// A per-bone override naming a bone the skeleton lacks is surfaced as a warning
				RULE_CASE(BlendSpace_0029, OverrideBoneMissing, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FPerBoneInterpolation Override;
					Override.BoneReference.BoneName = FName("NoSuchBone");
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					return true;
				});
				// A negative per-bone override speed is surfaced as a warning
				RULE_CASE(BlendSpace_0011, OverrideSpeedNegative, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FPerBoneInterpolation Override;
					Override.BoneReference.BoneName = FName("root");
					Override.InterpolationSpeedPerSec = -1.0f;
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					return true;
				});
				// A blend profile kept in manual override mode is never read, surfaced as info
				RULE_CASE(BlendSpace_0030, BlendProfileInManualMode, [](FFixture& F)
				{
					FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					TTestHandle<UBlendProfile> Profile = F.AddInside<UBlendProfile>(F.BlendSpace->GetSkeleton(), TEXT("BP_Fixture"));
					Profile->SetSkeleton(F.BlendSpace->GetSkeleton());
					Profile->Mode = EBlendProfileMode::BlendMask;
					F.BlendSpace.PerBoneBlendProfile().BlendProfile = Profile;
					return true;
				});
				// Manual overrides kept in blend profile mode are never read, surfaced as info
				RULE_CASE(BlendSpace_0030, OverridesInBlendProfileMode, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FPerBoneInterpolation Override;
					Override.BoneReference.BoneName = FName("root");
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					F.BlendSpace.PerBoneBlendMode() = EBlendSpacePerBoneBlendMode::BlendProfile;
					return true;
				});
				// The same overrides in manual override mode are read and accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0030, OverridesInManualMode, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FPerBoneInterpolation Override;
					Override.BoneReference.BoneName = FName("root");
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					return true;
				});
				// Blend profile smoothing without a profile is surfaced as a warning
				RULE_CASE(BlendSpace_0031, BlendProfileMissing, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.PerBoneBlendMode() = EBlendSpacePerBoneBlendMode::BlendProfile;
					return true;
				});
				// A blend profile of an incompatible skeleton is surfaced as a warning
				RULE_CASE(BlendSpace_0107, BlendProfileOfForeignSkeleton, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					TTestHandle<UBlendProfile> Profile = F.AddInside<UBlendProfile>(Other, TEXT("BP_Fixture"));
					Profile->SetSkeleton(Other);
					Profile->Mode = EBlendProfileMode::BlendMask;
					F.BlendSpace.PerBoneBlendMode() = EBlendSpacePerBoneBlendMode::BlendProfile;
					F.BlendSpace.PerBoneBlendProfile().BlendProfile = Profile;
					return true;
				});
				// A blend profile of a skeleton the blend space's skeleton declares compatible is accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0107, BlendProfileOfCompatibleSkeleton, [](FFixture& F)
				{
					FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					F.BlendSpace->GetSkeleton()->AddCompatibleSkeleton(Other);
					TTestHandle<UBlendProfile> Profile = F.AddInside<UBlendProfile>(Other, TEXT("BP_Fixture"));
					Profile->SetSkeleton(Other);
					Profile->Mode = EBlendProfileMode::BlendMask;
					F.BlendSpace.PerBoneBlendMode() = EBlendSpacePerBoneBlendMode::BlendProfile;
					F.BlendSpace.PerBoneBlendProfile().BlendProfile = Profile;
					return true;
				});
				// A blend profile that is not a blend mask is surfaced as a warning
				RULE_CASE(BlendSpace_0108, BlendProfileNotMask, [](FFixture& F)
				{
					FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					TTestHandle<UBlendProfile> Profile = F.AddInside<UBlendProfile>(F.BlendSpace->GetSkeleton(), TEXT("BP_Fixture"));
					Profile->SetSkeleton(F.BlendSpace->GetSkeleton());
					Profile->Mode = EBlendProfileMode::TimeFactor;
					F.BlendSpace.PerBoneBlendMode() = EBlendSpacePerBoneBlendMode::BlendProfile;
					F.BlendSpace.PerBoneBlendProfile().BlendProfile = Profile;
					return true;
				});
				// A negative blend profile weight speed is surfaced as a warning
				RULE_CASE(BlendSpace_0011, ProfileSpeedNegative, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.PerBoneBlendMode() = EBlendSpacePerBoneBlendMode::BlendProfile;
					F.BlendSpace.PerBoneBlendProfile().TargetWeightInterpolationSpeedPerSec = -1.0f;
					return true;
				});
				// A negative target weight speed is surfaced as a warning
				RULE_CASE(BlendSpace_0011, WeightSpeedNegative, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->TargetWeightInterpolationSpeedPerSec = -1.0f;
					return true;
				});
				// A negative smoothing time is surfaced as a warning
				RULE_CASE(BlendSpace_0011, SmoothingTimeNegative, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationTime = -1.0f;
					return true;
				});
				// A negative smoothing max speed is surfaced as a warning
				RULE_CASE(BlendSpace_0011, SmoothingMaxSpeedNegative, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].MaxSpeed = -1.0f;
					return true;
				});
				// A negative smoothing damping ratio is surfaced as a warning
				RULE_CASE(BlendSpace_0011, SmoothingDampingNegative, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].DampingRatio = -1.0f;
					return true;
				});
				// Spring-damper smoothing with a zero damping ratio is surfaced as a warning
				RULE_CASE(BlendSpace_0032, UndampedSpring, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationType = EFilterInterpolationType::BSIT_SpringDamper;
					F.BlendSpace->InterpolationParam[0].InterpolationTime = 0.5f;
					F.BlendSpace->InterpolationParam[0].DampingRatio = 0.0f;
					return true;
				});
				// A smoothing type without a smoothing time is never read, surfaced as info
				RULE_CASE(BlendSpace_0034, TypeWithoutSmoothingTime, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationType = EFilterInterpolationType::BSIT_Average;
					return true;
				});
				// A damping ratio on exponential smoothing is never read, surfaced as info
				RULE_CASE(BlendSpace_0034, DampingOnExponentialSmoothing, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationTime = 0.5f;
					F.BlendSpace->InterpolationParam[0].InterpolationType = EFilterInterpolationType::BSIT_ExponentialDecay;
					F.BlendSpace->InterpolationParam[0].DampingRatio = 0.5f;
					return true;
				});
				// A max speed on averaged smoothing is never read, surfaced as info
				RULE_CASE(BlendSpace_0034, MaxSpeedOnAveragedSmoothing, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationTime = 0.5f;
					F.BlendSpace->InterpolationParam[0].InterpolationType = EFilterInterpolationType::BSIT_Average;
					F.BlendSpace->InterpolationParam[0].MaxSpeed = 90.0f;
					return true;
				});
				// A damping ratio on spring-damper smoothing is read and accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0034, DampingOnSpringDamper, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationTime = 0.5f;
					F.BlendSpace->InterpolationParam[0].InterpolationType = EFilterInterpolationType::BSIT_SpringDamper;
					F.BlendSpace->InterpolationParam[0].DampingRatio = 0.5f;
					return true;
				});
				// A max speed on exponential smoothing is read and accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0034, MaxSpeedOnExponentialSmoothing, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationTime = 0.5f;
					F.BlendSpace->InterpolationParam[0].InterpolationType = EFilterInterpolationType::BSIT_ExponentialDecay;
					F.BlendSpace->InterpolationParam[0].MaxSpeed = 90.0f;
					return true;
				});
				// Smoothing on an axis no class of the family shows is never read, surfaced as info
				RULE_CASE(BlendSpace_0033, SmoothingOnHiddenAxis, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[2].InterpolationTime = 0.5f;
					return true;
				});
				// The same smoothing on the first axis, which every class shows, is read and accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0033, SmoothingOnShownAxis, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->InterpolationParam[0].InterpolationTime = 0.5f;
					return true;
				});
				// Mesh space blending without per-bone entries is surfaced as a warning
				RULE_CASE(BlendSpace_0035, MeshSpaceBlendingWithoutPerBoneEntries, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->bAllowMeshSpaceBlending = true;
					return true;
				});
				// Mesh space blending with per-bone entries on samples that are already mesh-space rotation additives is surfaced as a warning
				RULE_CASE(BlendSpace_0035, MeshSpaceBlendingOnMeshSpaceSamples, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					for (FAnimSequenceHandle Sequence : { Sequences.SequenceA, Sequences.SequenceB })
					{
						Sequence->AdditiveAnimType = AAT_RotationOffsetMeshSpace;
						Sequence->RefPoseType = ABPT_RefPose;
					}
					F.BlendSpace.Rebuild();
					FPerBoneInterpolation Override;
					Override.BoneReference.BoneName = FName("root");
					F.BlendSpace.ManualPerBoneOverrides().Add(Override);
					F.BlendSpace->bAllowMeshSpaceBlending = true;
					return true;
				});
			}

			// Mirroring
			{
				// A mirrored sample without a mirror data table is surfaced as a warning
				RULE_CASE(BlendSpace_0036, MirrorWithoutTable, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.Samples()[0].bMirror = true;
					return true;
				});
				// A mirror data table with no mirrored sample is surfaced as info
				RULE_CASE(BlendSpace_0037, TableWithoutMirror, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->MirrorDataTable = F.Add<UMirrorDataTable>(TEXT("MDT_Fixture"), F.BlendSpace->GetSkeleton());
					return true;
				});
				// A mirror data table of an incompatible skeleton is refused
				RULE_CASE(BlendSpace_0109, MirrorTableOfForeignSkeleton, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					F.BlendSpace.Samples()[0].bMirror = true;
					F.BlendSpace->MirrorDataTable = F.Add<UMirrorDataTable>(TEXT("MDT_Fixture"), Other);
					return true;
				});
				// A mirror data table of a skeleton the blend space's skeleton declares compatible is accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0109, MirrorTableOfCompatibleSkeleton, [](FFixture& F)
				{
					FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					FSkeletonHandle Other = F.Add<USkeleton>(TEXT("SK_Other")).SingleBone();
					F.BlendSpace->GetSkeleton()->AddCompatibleSkeleton(Other);
					F.BlendSpace.Samples()[0].bMirror = true;
					F.BlendSpace->MirrorDataTable = F.Add<UMirrorDataTable>(TEXT("MDT_Fixture"), Other);
					return true;
				});
			}

			// Sync
			{
				// Marker patterns in different vocabularies (a sequence that brought another family's marker names) are surfaced as a warning: no pattern can match whatever the order
				RULE_CASE(BlendSpace_0038, DifferentMarkerNames, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("X") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// The same names in counts that do not close are accepted by 0038: they are 0039's
				RULE_CASE_NOT_REPORTED(BlendSpace_0038, PatternsDoNotClose, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R"), FName("L") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// One vocabulary in counts that cannot close the same cycle (L R against L R L) is surfaced as a warning: the engine finds no leader
				RULE_CASE(BlendSpace_0039, PatternsDoNotClose, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R"), FName("L") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// Different marker names are accepted by 0039: they are 0038's
				RULE_CASE_NOT_REPORTED(BlendSpace_0039, DifferentMarkerNames, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("X") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// Six and four markers of one alternation are accepted: the engine compares patterns cyclically and lets their lengths differ (FSyncPattern::DoesPatternMatch)
				RULE_CASE_NOT_REPORTED(BlendSpace_0039, CyclesOfDifferentLength, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R"), FName("L"), FName("R"), FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R"), FName("L"), FName("R") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// A pattern that starts on the other foot is accepted for the same reason
				RULE_CASE_NOT_REPORTED(BlendSpace_0039, PatternStartsOnOtherFoot, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("R"), FName("L") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// Match Sync Phases without markers to sync on is surfaced as a warning
				RULE_CASE(BlendSpace_0040, MatchSyncPhasesWithoutMarkers, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace->bShouldMatchSyncPhases = true;
					return true;
				});
				// Match Sync Phases with matching markers but marker sync turned off is surfaced as a warning
				RULE_CASE(BlendSpace_0040, MatchSyncPhasesWithMarkerSyncOff, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R") });
					F.BlendSpace->bAllowMarkerBasedSync = false;
					F.BlendSpace->bShouldMatchSyncPhases = true;
					F.BlendSpace.Rebuild();
					return true;
				});
				// Match Sync Phases with marker sync running (both samples carry L R, sync allowed) is accepted
				RULE_CASE_NOT_REPORTED(BlendSpace_0040, MatchSyncPhasesWithMarkerSync, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R") });
					F.BlendSpace->bShouldMatchSyncPhases = true;
					F.BlendSpace.Rebuild();
					return true;
				});
				// Match Sync Phases with marker patterns that find no leader (L R against L R L) is surfaced as a warning
				RULE_CASE(BlendSpace_0040, MatchSyncPhasesWithDisagreeingPatterns, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R"), FName("L") });
					F.BlendSpace->bShouldMatchSyncPhases = true;
					F.BlendSpace.Rebuild();
					return true;
				});
				// Markers on one sample only are surfaced as info: the other follows normalized time inside the marker-synced blend
				RULE_CASE(BlendSpace_0041, MarkersOnOneSampleOnly, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					F.BlendSpace.Rebuild();
					return true;
				});
				// A markerless sample is accepted when the marker patterns find no leader (L R against L R L): every sample follows normalized time, 0039 reports the patterns
				RULE_CASE_NOT_REPORTED(BlendSpace_0041, MarkerlessSampleWithoutALeader, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R"), FName("L") });
					const EAdditiveAnimationType AdditiveType = F.BlendSpace->IsValidAdditiveType(AAT_None) ? AAT_None : AAT_RotationOffsetMeshSpace;
					F.BlendSpace.Sample(F.Add<UAnimSequence>(TEXT("Seq_Markerless"), F.BlendSpace->GetSkeleton(), 30, AdditiveType), FVector(50.0, 0.0, 0.0)).Rebuild();
					return true;
				});
				// A single-frame sample that carries markers (both patterns match, so it can lead the sync) is surfaced as a warning
				RULE_CASE(BlendSpace_0042, SingleFrameMarkerLeader, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R") });
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 3;
					F.BlendSpace.Rebuild();
					return true;
				});
				// The same single-frame sample is accepted when the patterns find no leader (L R against L R L): nothing leads, 0039 reports the patterns
				RULE_CASE_NOT_REPORTED(BlendSpace_0042, SingleFrameSampleWithoutALeader, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA.SyncMarkers({ FName("L"), FName("R") });
					Sequences.SequenceB.SyncMarkers({ FName("L"), FName("R"), FName("L") });
					F.BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
					F.BlendSpace.Samples()[0].FrameIndexToSample = 3;
					F.BlendSpace.Rebuild();
					return true;
				});
				// A notify on a sample animation with the trigger mode None is surfaced as info
				RULE_CASE(BlendSpace_0043, NotifiesWithTriggerModeNone, [](FFixture& F)
				{
					FixtureTypes::FOwnedTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupOwnedTwoSampleBlendSpace(F);
					Sequences.SequenceA->Notifies.Add(FAnimNotifyEvent());
					F.BlendSpace->NotifyTriggerMode = ENotifyTriggerMode::None;
					return true;
				});
			}

			// BlendSpace1D catalogue
			{
				// AxisToScaleAnimation set on a 1D blend space is surfaced as info; on a 2D class the same value is a legitimate scaling axis and the 1D rule must stay silent
				RULE_CASE(BlendSpace1D_0001, AxisToScaleOn1D, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					F.BlendSpace.AxisToScaleAnimation() = BSA_X;
					return true;
				});
				// A triangulation direction off the class default on a 1D blend space is surfaced as info: a 1D blend space never triangulates
				RULE_CASE(BlendSpace1D_0001, TriangulationDirectionOn1D, [](FFixture& F)
				{
					FixtureTypes::SetupTwoSampleBlendSpace(F);
					const bool bDefaultIsRadial = GetDefault<UBlendSpace>(F.BlendSpace->GetClass())->PreferredTriangulationDirection == EPreferredTriangulationDirection::Radial;
					F.BlendSpace->PreferredTriangulationDirection = bDefaultIsRadial ? EPreferredTriangulationDirection::Tangential : EPreferredTriangulationDirection::Radial;
					return true;
				});
			}

			return Table;
		}();

		return Cases;
	}
}
