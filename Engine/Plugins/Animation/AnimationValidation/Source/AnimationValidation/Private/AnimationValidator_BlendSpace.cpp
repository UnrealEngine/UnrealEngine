// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidator_BlendSpace.h"

#include "AnimationValidationRule.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/BlendProfile.h"
#include "Animation/BlendSpace.h"
#include "Animation/MirrorDataTable.h"
#include "Animation/Skeleton.h"
#include "BlendSpace.catalogue.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include <limits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidator_BlendSpace)

#define LOCTEXT_NAMESPACE "AnimationValidator_BlendSpace"

using namespace UE::AnimationValidation;
using namespace UE::AnimationValidation::Rules;

namespace
{
	// Large 2D grids can consume tens of megabytes of serialized editor data.
	constexpr int32 GridDivisionsBudget = 64;

	// Reasonable number of samples within grid
	constexpr int32 SampleCountBudget = 128;

	FText DescribeSample(const FBlendSample& Sample, const int32 SampleIndex)
	{
		if (Sample.Animation)
		{
			return FText::Format(LOCTEXT("SampleWithAnimation", "{0} ({1})"), FText::AsNumber(SampleIndex), FText::FromName(Sample.Animation->GetFName()));
		}

		return FText::AsNumber(SampleIndex);
	}

	FText DescribeSkeleton(const USkeleton* Skeleton)
	{
		return Skeleton ? FText::FromName(Skeleton->GetFName()) : LOCTEXT("NoSkeletonName", "none");
	}

	struct FMarkerSyncState
	{
		bool bAnySampleHasMarkers = false;
		// Distinct marker name sets cannot share a sync pattern.
		bool bVocabulariesDiffer = false;
		TArray<FString> MarkerPatternLines;
		TArray<FString> MarkerlessSampleLines;
	};

	// The engine compares cyclic marker patterns; name sets only select the diagnostic.
	FMarkerSyncState ComputeMarkerSyncState(const UBlendSpace& BlendSpace)
	{
		FMarkerSyncState State;

		// An embedded blend space's samples are graph poses with no animation, so nothing carries markers
		if (!BlendSpace.IsAsset())
		{
			return State;
		}

		TSet<FName> FirstVocabulary;
		bool bHaveFirstVocabulary = false;
		const TArray<FBlendSample>& Samples = BlendSpace.GetBlendSamples();
		for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
		{
			if (!BlendSpace.IsSampleValid(SampleIndex))
			{
				continue;
			}
			if (Samples[SampleIndex].Animation->AuthoredSyncMarkers.IsEmpty())
			{
				State.MarkerlessSampleLines.Add(FString::Printf(TEXT("%d (%s)"), SampleIndex, *Samples[SampleIndex].Animation->GetName()));
				continue;
			}

			State.bAnySampleHasMarkers = true;

			TArray<FString> MarkerNames;
			TSet<FName> Vocabulary;
			for (const FAnimSyncMarker& Marker : Samples[SampleIndex].Animation->AuthoredSyncMarkers)
			{
				MarkerNames.Add(Marker.MarkerName.ToString());
				Vocabulary.Add(Marker.MarkerName);
			}
			State.MarkerPatternLines.Add(FString::Printf(TEXT("sample %d (%s): %s"), SampleIndex, *Samples[SampleIndex].Animation->GetName(), *FString::Join(MarkerNames, TEXT(" "))));

			if (!bHaveFirstVocabulary)
			{
				FirstVocabulary = MoveTemp(Vocabulary);
				bHaveFirstVocabulary = true;
			}
			else if (Vocabulary.Num() != FirstVocabulary.Num() || !FirstVocabulary.Includes(Vocabulary))
			{
				State.bVocabulariesDiffer = true;
			}
		}

		return State;
	}
}

void UAnimationValidator_BlendSpace::ValidateSamples(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator)
{
	const TArray<FBlendSample>& Samples = BlendSpace.GetBlendSamples();
	if (Samples.IsEmpty())
	{
		Report(Validator, BlendSpace, BlendSpace_0001, LOCTEXT("NoSamples", "Blend space does not contain samples, result of evaluation will be the reference pose."));
		return;
	}

	if (Samples.Num() > SampleCountBudget)
	{
		Report(Validator, BlendSpace, BlendSpace_0002, FText::Format(LOCTEXT("TooManySamples", "Blend space contains {0} samples, this will have an impact on runtime performance and memory. Advised to stay under the budget of {1} samples."), FText::AsNumber(Samples.Num()), FText::AsNumber(SampleCountBudget)));
	}

	const USkeleton* Skeleton = BlendSpace.GetSkeleton();
	const int32 NumShownAxes = BlendSpace.GetNumAxes();
	const UEnum* AdditiveTypeEnum = StaticEnum<EAdditiveAnimationType>();
	TOptional<EAdditiveAnimationType> FirstAdditiveType;
	bool bMixedAdditiveTypes = false;
	TArray<FString> RatesOutOfClamp;
	TArray<FString> HeldByZeroRate;
	TArray<FString> AdditiveTypesBySample;

	// Read the property clamp so the rule follows editor metadata.
	const FProperty* RateScaleProperty = FBlendSample::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FBlendSample, RateScale));
	const float RateScaleMin = RateScaleProperty->GetFloatMetaData(TEXT("ClampMin"));
	const float RateScaleMax = RateScaleProperty->GetFloatMetaData(TEXT("ClampMax"));
	const auto IsRateWithinClampedRange = [RateScaleMin, RateScaleMax](const float Rate)
	{
		return FMath::IsFinite(Rate) && Rate >= RateScaleMin && Rate <= RateScaleMax;
	};
	const FText RateClampText = FText::Format(LOCTEXT("RateClamp", "[{0}, {1}]"), FText::AsNumber(RateScaleMin), FText::AsNumber(RateScaleMax));

	for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
	{
		const FBlendSample& Sample = Samples[SampleIndex];
		const FText SampleText = DescribeSample(Sample, SampleIndex);
		const FText PositionText = FText::FromString(Sample.SampleValue.ToString());

		// Reject non-finite positions before the bounds check; an overflowing snap can create them.
		if (Sample.SampleValue.ContainsNaN())
		{
			Report(Validator, BlendSpace, BlendSpace_0003, FText::Format(LOCTEXT("SampleNotFinite", "Sample {0} has a position that is not finite: {1}."), SampleText, PositionText));
		}
		else if (!BlendSpace.IsSampleWithinBounds(Sample.SampleValue))
		{
			Report(Validator, BlendSpace, BlendSpace_0003, FText::Format(LOCTEXT("SampleOutOfBounds", "Sample {0} sits at {1}, which is outside the axis ranges."), SampleText, PositionText));
		}

		if (BlendSpace.IsTooCloseToExistingSamplePoint(Sample.SampleValue, SampleIndex))
		{
			// Report every sample that overlaps an earlier one, naming the first, so each member of a coincident group is named once.
			FText OtherSampleText = LOCTEXT("UnknownSample", "another sample");
			int32 FirstOtherIndex = INDEX_NONE;
			for (int32 OtherIndex = 0; OtherIndex < Samples.Num(); ++OtherIndex)
			{
				if (OtherIndex != SampleIndex && BlendSpace.IsSameSamplePoint(Sample.SampleValue, Samples[OtherIndex].SampleValue))
				{
					OtherSampleText = DescribeSample(Samples[OtherIndex], OtherIndex);
					FirstOtherIndex = OtherIndex;
					break;
				}
			}

			if (FirstOtherIndex == INDEX_NONE || FirstOtherIndex < SampleIndex)
			{
				Report(Validator, BlendSpace, BlendSpace_0004, FText::Format(LOCTEXT("SampleNotUnique", "Sample {0} sits at {1}, which overlaps with the position of sample {2}."), SampleText, PositionText, OtherSampleText));
			}
		}

		// Hidden axes do not affect runtime dimensions, so nonzero values are stale data.
		for (int32 HiddenAxis = NumShownAxes; HiddenAxis < 3; ++HiddenAxis)
		{
			if (!FMath::IsNearlyZero(Sample.SampleValue[HiddenAxis]))
			{
				Report(Validator, BlendSpace, BlendSpace_0005, FText::Format(LOCTEXT("SampleOnHiddenAxis", "Sample {0} has a non-zero value {1} on axis {2}, which this blend space does not use and expects to be zero."), SampleText, FText::AsNumber(Sample.SampleValue[HiddenAxis]), FText::AsNumber(HiddenAxis)));
			}
		}

		// A sample with no play length or single-frame output never reads its rate, so the clamp is cosmetic.
		// Report shared rate faults once for a pose blend.
		const bool bSampleAdvances = Sample.Animation != nullptr && Sample.Animation->GetPlayLength() > 0.0f && !Sample.bUseSingleFrameForBlending;
		const bool bSampleRateInClamp = IsRateWithinClampedRange(Sample.RateScale);
		if (bSampleAdvances && Sample.RateScale == 0.0f)
		{
			// A zero rate holds the first frame despite the editor clamp.
			HeldByZeroRate.Add(FString::Printf(TEXT("%d (%s)"), SampleIndex, *Sample.Animation->GetName()));
		}
		else if (bSampleAdvances && !bSampleRateInClamp)
		{
			RatesOutOfClamp.Add(FString::Printf(TEXT("%d (%s): %g"), SampleIndex, *Sample.Animation->GetName(), Sample.RateScale));
		}

		if (Sample.bUseSingleFrameForBlending && Sample.RateScale != Sample.GetEffectiveRateScale())
		{
			Report(Validator, BlendSpace, BlendSpace_0006, FText::Format(LOCTEXT("SingleFrameRateScale", "Sample {0} uses single-frame blending, which ignores its RateScale of {1}."), SampleText, FText::AsNumber(Sample.RateScale)));
		}

		if (!Sample.bUseSingleFrameForBlending && Sample.FrameIndexToSample != 0)
		{
			Report(Validator, BlendSpace, BlendSpace_0007, FText::Format(LOCTEXT("FrameIndexWithoutSingleFrame", "Sample {0} plays its animation, which ignores its single frame index of {1}."), SampleText, FText::AsNumber(Sample.FrameIndexToSample)));
		}

		const UAnimSequence* Animation = Sample.Animation;
		if (Animation == nullptr)
		{
			Report(Validator, BlendSpace, BlendSpace_0008, FText::Format(LOCTEXT("SampleWithoutAnimation", "Sample {0} has no animation and has no effect on evaluation."), SampleText));
			continue;
		}

		const FText AnimationPath = FText::FromString(Animation->GetPathName());
		if (!UBlendSpace::IsSingleFrameBlendingIndexInBounds(Sample))
		{
			if (Animation->IsDataModelValid())
			{
				Report(Validator, BlendSpace, BlendSpace_0009, FText::Format(LOCTEXT("SingleFrameIndexOutOfBounds", "Sample {0}: single frame index {1} is outside the {3} frames of {2}."), SampleText, FText::AsNumber(Sample.FrameIndexToSample), AnimationPath, FText::AsNumber(Animation->GetDataModelInterface()->GetNumberOfFrames())));
			}
			else
			{
				Report(Validator, BlendSpace, BlendSpace_0009, FText::Format(LOCTEXT("SingleFrameWithoutDataModel", "Sample {0}: animation {1} has no valid data model, so its single frame index {2} cannot be checked and the sample is excluded."), SampleText, AnimationPath, FText::AsNumber(Sample.FrameIndexToSample)));
			}
		}

		if (Animation->GetSkeleton() == nullptr)
		{
			Report(Validator, BlendSpace, BlendSpace_0101, FText::Format(LOCTEXT("SampleAnimationWithoutSkeleton", "Sample {0}: animation {1} has no target skeleton."), SampleText, AnimationPath));
		}
		else if (Skeleton)
		{
			if (!Skeleton->IsCompatibleForRuntime(Animation->GetSkeleton()))
			{
				Report(Validator, BlendSpace, BlendSpace_0102, FText::Format(LOCTEXT("SampleSkeletonIncompatible", "Sample {0}: animation {1} targets {2}, which is not compatible with blend space target skeleton {3}."), SampleText, AnimationPath, DescribeSkeleton(Animation->GetSkeleton()), DescribeSkeleton(Skeleton)));
			}
			else if (Animation->GetSkeleton() != Skeleton)
			{
				Report(Validator, BlendSpace, BlendSpace_0103, FText::Format(LOCTEXT("SampleSkeletonDiffers", "Sample {0}: animation {1} targets {2}, a compatible but different skeleton than the blend space target skeleton {3}."), SampleText, AnimationPath, DescribeSkeleton(Animation->GetSkeleton()), DescribeSkeleton(Skeleton)));
			}
		}

		// Not valid: an animation base without its base sequence, or a single-frame base with a negative frame
		if (Animation->AdditiveAnimType != AAT_None && !Animation->IsValidAdditive())
		{
			Report(Validator, BlendSpace, BlendSpace_0104, FText::Format(LOCTEXT("SampleInvalidAdditive", "Sample {0}: additive animation {1} has no valid base pose (sequence or frame)."), SampleText, AnimationPath));
		}

		if (Sample.GetSamplePlayLength() <= 0.0f)
		{
			Report(Validator, BlendSpace, BlendSpace_0105, FText::Format(LOCTEXT("SampleZeroLength", "Sample {0}: animation {1} does not have a valid play length."), SampleText, AnimationPath));
		}

		// The animation rate multiplies the sample rate at tick time.
		// Check the product only when the sample advances and its own rate meets the editor clamp.
		const float EffectiveRate = Animation->RateScale * Sample.GetEffectiveRateScale();
		if (bSampleAdvances && Animation->RateScale == 0.0f)
		{
			HeldByZeroRate.Add(FString::Printf(TEXT("%d (%s, the animation's own rate)"), SampleIndex, *Animation->GetName()));
		}
		else if (bSampleAdvances && bSampleRateInClamp && !IsRateWithinClampedRange(EffectiveRate))
		{
			Report(Validator, BlendSpace, BlendSpace_0106, FText::Format(LOCTEXT("EffectiveRateOutOfClamp", "Sample {0}: animation {1} plays at {2} times speed, its own RateScale of {3} times the sample's; outside {4} it stands still, runs backwards or runs too fast."), SampleText, AnimationPath, FText::AsNumber(EffectiveRate), FText::AsNumber(Animation->RateScale), RateClampText));
		}

		const EAdditiveAnimationType AdditiveType = Animation->AdditiveAnimType;
		AdditiveTypesBySample.Add(FString::Printf(TEXT("%d (%s): %s"), SampleIndex, *Animation->GetName(), *AdditiveTypeEnum->GetDisplayNameTextByValue(AdditiveType).ToString()));
		if (!FirstAdditiveType.IsSet())
		{
			FirstAdditiveType = AdditiveType;
		}
		else if (FirstAdditiveType.GetValue() != AdditiveType)
		{
			bMixedAdditiveTypes = true;
		}

		if (!BlendSpace.IsValidAdditiveType(AdditiveType))
		{
			Report(Validator, BlendSpace, BlendSpace_0010, FText::Format(LOCTEXT("AimOffsetSampleNotMeshSpace", "Sample {0}: animation {1} is not a mesh-space rotation additive, which is expected for an aim offset."), SampleText, AnimationPath));
		}
	}

	if (!RatesOutOfClamp.IsEmpty())
	{
		Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("RateScaleOutOfClamp", "Blend space has {0} sample(s) with a RateScale outside {2}, the editor's clamp: {1}."), FText::AsNumber(RatesOutOfClamp.Num()), FText::FromString(FString::Join(RatesOutOfClamp, TEXT(", "))), RateClampText));
	}

	if (!HeldByZeroRate.IsEmpty())
	{
		Report(Validator, BlendSpace, BlendSpace_0012, FText::Format(LOCTEXT("SamplesHeldByZeroRate", "Blend space has {0} sample(s) held on their first frame by a RateScale of 0: {1}. Consider switching to Use Single Frame For Blending with an explicit frame index instead."), FText::AsNumber(HeldByZeroRate.Num()), FText::FromString(FString::Join(HeldByZeroRate, TEXT(", ")))));
	}

	if (bMixedAdditiveTypes)
	{
		Report(Validator, BlendSpace, BlendSpace_0013, FText::Format(LOCTEXT("MixedAdditiveTypes", "Blend space samples mix additive types and blending them produces a wrong pose: {0}. Ensure all samples have a consistent additive type."), FText::FromString(FString::Join(AdditiveTypesBySample, TEXT("; ")))));
	}
}

void UAnimationValidator_BlendSpace::ValidateAxes(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator)
{
	const int32 NumShownAxes = BlendSpace.GetNumAxes();
	// Validate hidden axes too; scripted writes can bypass load-time repair.
	TArray<FVector> SnappedValues;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const FBlendParameter& Parameter = BlendSpace.GetBlendParameter(Axis);
		const FText AxisName = FText::FromString(Parameter.DisplayName);
		const bool bShownAxis = Axis < NumShownAxes;
		if (Parameter.GridNum < 1)
		{
			Report(Validator, BlendSpace, BlendSpace_0014, FText::Format(LOCTEXT("GridNumBelowOne", "Axis {0} ({1}) has an invalid grid division value of {2}, expected range is between 1 and {3}."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.GridNum), FText::AsNumber(FBlendParameter::MaxGridNum)));
		}
		else if (Parameter.GridNum > FBlendParameter::MaxGridNum)
		{
			Report(Validator, BlendSpace, BlendSpace_0015, FText::Format(LOCTEXT("GridNumAboveMax", "Axis {0} ({1}) has {2} grid divisions, above expected maximum of {3}."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.GridNum), FText::AsNumber(FBlendParameter::MaxGridNum)));
		}
		else if (BlendSpace.bInterpolateUsingGrid && bShownAxis && Parameter.GridNum > GridDivisionsBudget)
		{
			// Grid interpolation stores each grid point; triangulation uses divisions only in the editor.
			int64 GridElements = 1;
			for (int32 ShownAxis = 0; ShownAxis < NumShownAxes; ++ShownAxis)
			{
				GridElements *= static_cast<int64>(FMath::Max(BlendSpace.GetBlendParameter(ShownAxis).GridNum, 0)) + 1;
			}

			Report(Validator, BlendSpace, BlendSpace_0016, FText::Format(LOCTEXT("GridNumAboveBudget", "Axis {0} ({1}) has {2} grid divisions, above the budget of {3}; the grid holds {4} elements (about {5} KB). Consider using fewer divisions or triangulation, which needs no grid."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.GridNum), FText::AsNumber(GridDivisionsBudget), FText::AsNumber(GridElements), FText::AsNumber(GridElements * static_cast<int64>(sizeof(FEditorElement)) / 1024)));
		}

		// Check finite bounds before range comparisons; a non-finite value can bypass them.
		// Finite bounds can also produce a non-finite grid step when their difference overflows.
		const bool bRangeFinite = FMath::IsFinite(Parameter.Min) && FMath::IsFinite(Parameter.Max) && FMath::IsFinite(Parameter.Max - Parameter.Min);
		if (!bRangeFinite)
		{
			Report(Validator, BlendSpace, BlendSpace_0017, FText::Format(LOCTEXT("RangeNotFinite", "Axis {0} ({1}) has a range [{2}, {3}] which is not finite."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.Min), FText::AsNumber(Parameter.Max)));
		}
		else if (Parameter.Max <= Parameter.Min)
		{
			Report(Validator, BlendSpace, BlendSpace_0018, FText::Format(LOCTEXT("MaxNotAboveMin", "Axis {0} ({1}) is ill-formed: Max {2} at or below Min {3}."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.Max), FText::AsNumber(Parameter.Min)));
		}
		else if (Parameter.GridNum >= 1 && Parameter.Min + (Parameter.Max - Parameter.Min) / Parameter.GridNum <= Parameter.Min)
		{
			// A grid step below float spacing cannot move the lower bound.
			Report(Validator, BlendSpace, BlendSpace_0019, FText::Format(LOCTEXT("StepCollapses", "Axis {0} ({1}) has a range [{2}, {3}] that {4} grid divisions cannot split at float precision."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.Min), FText::AsNumber(Parameter.Max), FText::AsNumber(Parameter.GridNum)));
		}

		if (bShownAxis && bRangeFinite && Parameter.Max > Parameter.Min)
		{
			// Below this width, squared sample distances lose float precision during triangulation.
			constexpr float MinAxisWidth = 1.0e-6f;
			// Narrow axes near large bounds expose too few distinct float inputs.
			constexpr float MinRelativeAxisWidth = 1.0e-4f;

			const float Width = Parameter.Max - Parameter.Min;
			const float Magnitude = FMath::Max(FMath::Abs(Parameter.Min), FMath::Abs(Parameter.Max));
			if (Width < MinAxisWidth)
			{
				Report(Validator, BlendSpace, BlendSpace_0020, FText::Format(LOCTEXT("AxisTooNarrow", "Axis {0} ({1}) has a width of {2}, which falls below the minimum of {3}."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Width), FText::AsNumber(MinAxisWidth)));
			}
			else if (Width < Magnitude * MinRelativeAxisWidth)
			{
				// The larger bound estimates float spacing within a factor of two.
				const float Spacing = Magnitude * std::numeric_limits<float>::epsilon();
				const int32 DistinctInputs = FMath::FloorToInt(Width / Spacing);
				Report(Validator, BlendSpace, BlendSpace_0020, FText::Format(LOCTEXT("AxisWidthBelowPrecision", "Axis {0} ({1}) spans [{2}, {3}]; at bounds of this size float precision leaves only about {4} distinct input values across the axis."), FText::AsNumber(Axis), AxisName, FText::AsNumber(Parameter.Min), FText::AsNumber(Parameter.Max), FText::AsNumber(DistinctInputs)));
			}
		}

		if (bShownAxis && Parameter.bSnapToGrid && Parameter.IsValidAxis())
		{
			// Report only positions that the next validation pass would snap.
			if (SnappedValues.IsEmpty())
			{
				BlendSpace.GetSnappedSampleValues(SnappedValues);
			}

			const TArray<FBlendSample>& Samples = BlendSpace.GetBlendSamples();
			for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
			{
				const double Value = Samples[SampleIndex].SampleValue[Axis];
				if (!Samples[SampleIndex].SampleValue.ContainsNaN() && !FMath::IsNearlyEqual(Value, SnappedValues[SampleIndex][Axis], static_cast<double>(UE_KINDA_SMALL_NUMBER)))
				{
					Report(Validator, BlendSpace, BlendSpace_0021, FText::Format(LOCTEXT("SampleNotSnapped", "Axis {0} ({1}) expects all samples to sit on its grid, but sample {2} sits at {3}, off the grid."), FText::AsNumber(Axis), AxisName, DescribeSample(Samples[SampleIndex], SampleIndex), FText::AsNumber(Value)));
					break;
				}
			}
		}
	}

	// One-dimensional assets read a separate setting for axis scaling.
	const EBlendSpaceAxis AxisToScale = BlendSpace.GetAxisToScale();
	if (AxisToScale != BSA_None)
	{
		// Axis scaling multiplies raw-to-filtered and filtered-to-clamped input ratios.
		// A wrapping axis without smoothing keeps both ratios at one; clamped axes can still extrapolate.
		const int32 ScaledAxis = AxisToScale == BSA_X ? 0 : 1;
		if (BlendSpace.InterpolationParam[ScaledAxis].InterpolationTime <= 0.0f && BlendSpace.GetBlendParameter(ScaledAxis).bWrapInput)
		{
			Report(Validator, BlendSpace, BlendSpace_0022, FText::Format(LOCTEXT("AxisScaleOnWrappingAxisWithoutSmoothing", "Blend space scales animation along axis {0}, which wraps and has no input smoothing; its input is never clamped or filtered, so the setting has no effect."), FText::AsNumber(ScaledAxis)));
		}
	}
}

void UAnimationValidator_BlendSpace::ValidateLayout(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator)
{
	const int32 NumShownAxes = BlendSpace.GetNumAxes();
	const bool bIs1D = NumShownAxes == 1;
	const bool bIs2D = NumShownAxes == 2;
	const TArray<FBlendSample>& Samples = BlendSpace.GetBlendSamples();
	TArray<int32> ValidSamples;
	for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
	{
		if (BlendSpace.IsSampleValid(SampleIndex))
		{
			ValidSamples.Add(SampleIndex);
		}
	}

	// Collinear samples cannot form a triangle, so the lookup plays only two.
	// An axis-aligned line remains valid because the engine drops its fixed dimension.
	if (bIs2D && ValidSamples.Num() >= 3 && BlendSpace.CanRebuildRuntimeData() && BlendSpace.GetDimensionIndices().Num() == 2)
	{
		// The first valid sample sets the origin; the next distinct sample sets the direction.
		const FVector2D Origin(Samples[ValidSamples[0]].SampleValue);
		FVector2D Direction = FVector2D::ZeroVector;
		for (int32 Index = 1; Index < ValidSamples.Num() && Direction.IsNearlyZero(); ++Index)
		{
			Direction = FVector2D(Samples[ValidSamples[Index]].SampleValue) - Origin;
		}

		bool bCollinear = Direction.Normalize(UE_KINDA_SMALL_NUMBER);
		for (int32 Index = 1; Index < ValidSamples.Num() && bCollinear; ++Index)
		{
			const FVector2D Offset = FVector2D(Samples[ValidSamples[Index]].SampleValue) - Origin;
			bCollinear = FMath::IsNearlyZero(FVector2D::CrossProduct(Offset, Direction), UE_KINDA_SMALL_NUMBER);
		}

		if (bCollinear)
		{
			Report(Validator, BlendSpace, BlendSpace_0023, FText::Format(LOCTEXT("SamplesCollinear", "All {0} samples sit on a single line, which cannot be triangulated. Spread the samples across the plane or use a 1D blend space."), FText::AsNumber(ValidSamples.Num())));
		}
	}

	// Grid interpolation reads only grid points; samples between them can lose weight or never play.
	if (BlendSpace.bInterpolateUsingGrid)
	{
		const TArray<FEditorElement>& Elements = BlendSpace.GetGridSamples();
		if (!Elements.IsEmpty())
		{
			TSet<int32> ReachedSamples;
			for (const FEditorElement& Element : Elements)
			{
				for (int32 Vertex = 0; Vertex < FEditorElement::MAX_VERTICES; ++Vertex)
				{
					if (Element.Indices[Vertex] != INDEX_NONE && Element.Weights[Vertex] > UE_SMALL_NUMBER)
					{
						ReachedSamples.Add(Element.Indices[Vertex]);
					}
				}
			}

			for (const int32 SampleIndex : ValidSamples)
			{
				if (!ReachedSamples.Contains(SampleIndex))
				{
					Report(Validator, BlendSpace, BlendSpace_0024, FText::Format(LOCTEXT("SampleStrandedByGrid", "Sample {0} has no weight in any grid element and never plays with grid interpolation. Move it onto a grid point or change the grid divisions."), DescribeSample(Samples[SampleIndex], SampleIndex)));
				}
			}
		}

		// Measure displacement as a fraction of one grid step.
		constexpr double GridPointTolerance = 1.0e-3;

		// The nearest grid point predicts each sample's effect under grid interpolation.
		auto NearestGridPoint = [&BlendSpace, NumShownAxes](const FVector& Value, TArray<int32>& OutGridIndices, FVector& OutGridPoint) -> bool
		{
			OutGridIndices.Reset();
			OutGridPoint = FVector::ZeroVector;
			for (int32 Axis = 0; Axis < NumShownAxes; ++Axis)
			{
				const FBlendParameter& Parameter = BlendSpace.GetBlendParameter(Axis);
				if (!Parameter.IsValidAxis())
				{
					return false;
				}

				const float GridSize = Parameter.GetGridSize();
				const int32 GridIndex = FMath::Clamp(FMath::RoundToInt32((Value[Axis] - Parameter.Min) / GridSize), 0, Parameter.GridNum);
				OutGridIndices.Add(GridIndex);
				OutGridPoint[Axis] = Parameter.Min + GridIndex * GridSize;
			}

			return true;
		};

		struct FNearestGridPoint
		{
			TArray<int32> GridIndices;
			FVector GridPoint = FVector::ZeroVector;
			bool bUsable = false;
		};
		TArray<FNearestGridPoint> NearestGridPoints;
		NearestGridPoints.SetNum(ValidSamples.Num());
		for (int32 Index = 0; Index < ValidSamples.Num(); ++Index)
		{
			FNearestGridPoint& Nearest = NearestGridPoints[Index];
			Nearest.bUsable = NearestGridPoint(Samples[ValidSamples[Index]].SampleValue, Nearest.GridIndices, Nearest.GridPoint);
		}

		// Ignore axes that all samples share; the runtime lookup drops those dimensions.
		const TArray<int32> DimensionIndices = BlendSpace.GetDimensionIndices();
		for (int32 Index = 0; Index < ValidSamples.Num(); ++Index)
		{
			const int32 SampleIndex = ValidSamples[Index];
			const FNearestGridPoint& Nearest = NearestGridPoints[Index];
			if (!Nearest.bUsable)
			{
				continue;
			}

			for (const int32 Axis : DimensionIndices)
			{
				if (Axis >= NumShownAxes)
				{
					continue;
				}

				const FBlendParameter& Parameter = BlendSpace.GetBlendParameter(Axis);
				const double Steps = (Samples[SampleIndex].SampleValue[Axis] - Parameter.Min) / Parameter.GetGridSize();
				if (!FMath::IsNearlyEqual(Steps, FMath::RoundToDouble(Steps), GridPointTolerance))
				{
					float OwnWeight = 0.0f;
					for (const FWeightedBlendSample& Weighted : BlendSpace.GetSampleWeightsAtPosition(Samples[SampleIndex].SampleValue))
					{
						OwnWeight += Weighted.SampleIndex == SampleIndex ? Weighted.SampleWeight : 0.0f;
					}
					Report(Validator, BlendSpace, BlendSpace_0025, FText::Format(LOCTEXT("SampleOffGridPoint", "Sample {0} sits at {1}, which is between grid points of axis {2} (nearest {3}); with grid interpolation it keeps {4} of its weight at its own position. Move it onto a grid point or snap the axis."), DescribeSample(Samples[SampleIndex], SampleIndex), FText::FromString(Samples[SampleIndex].SampleValue.ToString()), FText::AsNumber(Axis), FText::AsNumber(Nearest.GridPoint[Axis]), FText::AsNumber(FMath::RoundToFloat(OwnWeight * 100.0f) / 100.0f)));
					break;
				}
			}
		}

		// Two valid samples cannot both own the same nearest grid point.
		for (int32 First = 0; First < ValidSamples.Num(); ++First)
		{
			const FNearestGridPoint& FirstNearest = NearestGridPoints[First];
			if (!FirstNearest.bUsable)
			{
				break;
			}

			for (int32 Second = First + 1; Second < ValidSamples.Num(); ++Second)
			{
				const FNearestGridPoint& SecondNearest = NearestGridPoints[Second];
				if (SecondNearest.bUsable && FirstNearest.GridIndices == SecondNearest.GridIndices)
				{
					const FVector& FirstValue = Samples[ValidSamples[First]].SampleValue;
					const FVector& SecondValue = Samples[ValidSamples[Second]].SampleValue;
					Report(Validator, BlendSpace, BlendSpace_0026, FText::Format(LOCTEXT("SamplesShareGridPoint", "Samples {0} at {1} and {2} at {3} share the nearest grid point {4}; with grid interpolation only one of them owns it and the other never plays as authored. Move one, refine the grid so a grid point falls between them, or switch to triangulation."), DescribeSample(Samples[ValidSamples[First]], ValidSamples[First]), FText::FromString(FirstValue.ToString()), DescribeSample(Samples[ValidSamples[Second]], ValidSamples[Second]), FText::FromString(SecondValue.ToString()), FText::FromString(FirstNearest.GridPoint.ToString())));
				}
			}
		}
	}

	// A cyclic axis needs matching poses at both ends of each row.
	// When a mirror table exists, matching poses also need matching mirror states.
	const bool bMirrorTableSet = BlendSpace.MirrorDataTable != nullptr;
	for (int32 Axis = 0; Axis < NumShownAxes; ++Axis)
	{
		const FBlendParameter& Parameter = BlendSpace.GetBlendParameter(Axis);
		const bool bAxisWrapsInput = Parameter.bWrapInput;
		if (!bAxisWrapsInput || !Parameter.IsValidAxis())
		{
			continue;
		}

		const int32 OtherAxis = Axis == 0 ? 1 : 0;
		const double Tolerance = UE_KINDA_SMALL_NUMBER;
		auto HasCounterpartSampleOnAxis = [&Samples, &ValidSamples, Axis, OtherAxis, bIs1D, Tolerance, bMirrorTableSet](const int32 SampleIndex, const double OtherEnd) -> bool
		{
			const FBlendSample& Sample = Samples[SampleIndex];
			for (const int32 CandidateIndex : ValidSamples)
			{
				const FBlendSample& Candidate = Samples[CandidateIndex];
				const bool bSitsAtOppositeEnd = FMath::IsNearlyEqual(Candidate.SampleValue[Axis], OtherEnd, Tolerance);
				const bool bAlignedOnOtherAxis = bIs1D || FMath::IsNearlyEqual(Candidate.SampleValue[OtherAxis], Sample.SampleValue[OtherAxis], Tolerance);
				const bool bSameFrames = Candidate.bUseSingleFrameForBlending == Sample.bUseSingleFrameForBlending
					&& (!Sample.bUseSingleFrameForBlending || Candidate.FrameIndexToSample == Sample.FrameIndexToSample);
				const bool bSamePose = Candidate.Animation == Sample.Animation && bSameFrames && (!bMirrorTableSet || Candidate.bMirror == Sample.bMirror);
				if (bSitsAtOppositeEnd && bAlignedOnOtherAxis && bSamePose)
				{
					return true;
				}
			}

			return false;
		};

		int32 NumAtMin = 0;
		int32 NumAtMax = 0;
		int32 NumUnmatched = 0;
		for (const int32 SampleIndex : ValidSamples)
		{
			const double Value = Samples[SampleIndex].SampleValue[Axis];
			if (FMath::IsNearlyEqual(Value, static_cast<double>(Parameter.Min), Tolerance))
			{
				++NumAtMin;
				NumUnmatched += HasCounterpartSampleOnAxis(SampleIndex, Parameter.Max) ? 0 : 1;
			}
			else if (FMath::IsNearlyEqual(Value, static_cast<double>(Parameter.Max), Tolerance))
			{
				++NumAtMax;
				NumUnmatched += HasCounterpartSampleOnAxis(SampleIndex, Parameter.Min) ? 0 : 1;
			}
		}

		if (NumAtMin == 0 && NumAtMax == 0)
		{
			Report(Validator, BlendSpace, BlendSpace_0027, FText::Format(LOCTEXT("WrapSeamEmpty", "Axis {0} ({1}) has input wrapping enabled but no sample sits at {2} or {3}. Turn Wrap Input off unless the axis is cyclic, then put the same animation at both ends of the axis."), FText::AsNumber(Axis), FText::FromString(Parameter.DisplayName), FText::AsNumber(Parameter.Min), FText::AsNumber(Parameter.Max)));
		}
		else if (NumAtMin == 0 || NumAtMax == 0 || NumUnmatched > 0)
		{
			Report(Validator, BlendSpace, BlendSpace_0027, FText::Format(LOCTEXT("WrapSeamOpen", "Axis {0} ({1}) has input wrapping enabled but its loop does not close: {2} sample(s) at {3}, {4} at {5}, {6} without a counterpart at the other end of the axis. A cyclic axis needs the same animation at both ends of each row."), FText::AsNumber(Axis), FText::FromString(Parameter.DisplayName), FText::AsNumber(NumAtMin), FText::AsNumber(Parameter.Min), FText::AsNumber(NumAtMax), FText::AsNumber(Parameter.Max), FText::AsNumber(NumUnmatched)));
		}
	}
}

void UAnimationValidator_BlendSpace::ValidateSmoothing(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator)
{
	const USkeleton* Skeleton = BlendSpace.GetSkeleton();
	const EBlendSpacePerBoneBlendMode PerBoneBlendMode = BlendSpace.PerBoneBlendMode;
	const TArray<FPerBoneInterpolation>& ManualPerBoneOverrides = BlendSpace.ManualPerBoneOverrides;
	const FBlendSpaceBlendProfile& PerBoneBlendProfile = BlendSpace.PerBoneBlendProfile;

	if (PerBoneBlendMode == EBlendSpacePerBoneBlendMode::ManualPerBoneOverride)
	{
		TSet<FName> OverriddenBones;
		for (const FPerBoneInterpolation& Override : ManualPerBoneOverrides)
		{
			const FName BoneName = Override.BoneReference.BoneName;
			if (!BoneName.IsNone() && OverriddenBones.Contains(BoneName))
			{
				Report(Validator, BlendSpace, BlendSpace_0028, FText::Format(LOCTEXT("OverrideBoneRepeated", "Bone '{0}' has two per-bone overrides; only one speed is used."), FText::FromName(BoneName)));
			}
			OverriddenBones.Add(BoneName);

			if (Skeleton && (BoneName.IsNone() || Skeleton->GetReferenceSkeleton().FindBoneIndex(BoneName) == INDEX_NONE))
			{
				Report(Validator, BlendSpace, BlendSpace_0029, FText::Format(LOCTEXT("OverrideBoneMissing", "A per-bone override names bone '{0}', which {1} does not contain."), FText::FromName(BoneName), FText::FromName(Skeleton->GetFName())));
			}

			if (!FMath::IsFinite(Override.InterpolationSpeedPerSec) || Override.InterpolationSpeedPerSec < 0.0f)
			{
				Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("OverrideSpeedNegative", "The per-bone override for '{0}' has a negative or non-finite weight speed of {1}."), FText::FromName(BoneName), FText::AsNumber(Override.InterpolationSpeedPerSec)));
			}
		}

		if (PerBoneBlendProfile.BlendProfile != nullptr)
		{
			Report(Validator, BlendSpace, BlendSpace_0030, FText::Format(LOCTEXT("BlendProfileInManualMode", "Blend space uses manual per-bone overrides, which ignore the assigned blend profile {0}."), FText::FromName(PerBoneBlendProfile.BlendProfile->GetFName())));
		}
	}
	else
	{
		if (!ManualPerBoneOverrides.IsEmpty())
		{
			Report(Validator, BlendSpace, BlendSpace_0030, FText::Format(LOCTEXT("OverridesInBlendProfileMode", "Blend space uses a per-bone blend profile, which ignores its {0} manual per-bone override(s)."), FText::AsNumber(ManualPerBoneOverrides.Num())));
		}

		const UBlendProfile* BlendProfile = PerBoneBlendProfile.BlendProfile.Get();
		if (BlendProfile == nullptr)
		{
			Report(Validator, BlendSpace, BlendSpace_0031, LOCTEXT("BlendProfileMissing", "Blend space uses per-bone blend profile smoothing but no blend profile is assigned."));
		}
		else
		{
			if (Skeleton && !Skeleton->IsCompatibleForRuntime(BlendProfile->GetSkeleton().Get()))
			{
				Report(Validator, BlendSpace, BlendSpace_0107, FText::Format(LOCTEXT("BlendProfileForeignSkeleton", "Blend profile {0} belongs to skeleton {1}, which is not compatible with the target skeleton {2}."), FText::FromName(BlendProfile->GetFName()), DescribeSkeleton(BlendProfile->GetSkeleton().Get()), DescribeSkeleton(Skeleton)));
			}

			if (!BlendProfile->IsBlendMask())
			{
				Report(Validator, BlendSpace, BlendSpace_0108, FText::Format(LOCTEXT("BlendProfileNotMask", "Blend profile {0} is not a blend mask."), FText::FromName(BlendProfile->GetFName())));
			}
		}
		if (!FMath::IsFinite(PerBoneBlendProfile.TargetWeightInterpolationSpeedPerSec) || PerBoneBlendProfile.TargetWeightInterpolationSpeedPerSec < 0.0f)
		{
			Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("ProfileSpeedNegative", "The blend profile weight speed {0} is negative or not finite."), FText::AsNumber(PerBoneBlendProfile.TargetWeightInterpolationSpeedPerSec)));
		}
	}

	if (!FMath::IsFinite(BlendSpace.TargetWeightInterpolationSpeedPerSec) || BlendSpace.TargetWeightInterpolationSpeedPerSec < 0.0f)
	{
		Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("WeightSpeedNegative", "Blend space Target Weight Interpolation Speed Per Sec {0} is negative or not finite."), FText::AsNumber(BlendSpace.TargetWeightInterpolationSpeedPerSec)));
	}

	// Compare with the class defaults so subclasses keep their own valid values.
	const UBlendSpace* Defaults = GetDefault<UBlendSpace>(BlendSpace.GetClass());
	const int32 NumShownAxes = BlendSpace.GetNumAxes();

	// Check all three axes; scripted writes can store any value on a hidden axis.
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const FInterpolationParameter& Parameter = BlendSpace.InterpolationParam[Axis];
		const FInterpolationParameter& DefaultParameter = Defaults->InterpolationParam[Axis];
		// A NaN passes every "< 0" test; scripted writes can store one
		if (!FMath::IsFinite(Parameter.InterpolationTime) || Parameter.InterpolationTime < 0.0f)
		{
			Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("SmoothingTimeNegative", "Axis {0} has a negative or non-finite smoothing time of {1}."), FText::AsNumber(Axis), FText::AsNumber(Parameter.InterpolationTime)));
		}
		if (!FMath::IsFinite(Parameter.MaxSpeed) || Parameter.MaxSpeed < 0.0f)
		{
			Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("SmoothingMaxSpeedNegative", "Axis {0} has a negative or non-finite smoothing max speed of {1}."), FText::AsNumber(Axis), FText::AsNumber(Parameter.MaxSpeed)));
		}
		if (!FMath::IsFinite(Parameter.DampingRatio) || Parameter.DampingRatio < 0.0f)
		{
			Report(Validator, BlendSpace, BlendSpace_0011, FText::Format(LOCTEXT("SmoothingDampingNegative", "Axis {0} has a negative or non-finite smoothing damping ratio of {1}."), FText::AsNumber(Axis), FText::AsNumber(Parameter.DampingRatio)));
		}

		if (Parameter.InterpolationType == EFilterInterpolationType::BSIT_SpringDamper && Parameter.InterpolationTime > 0.0f && Parameter.DampingRatio <= 0.0f)
		{
			Report(Validator, BlendSpace, BlendSpace_0032, FText::Format(LOCTEXT("UndampedSpring", "Axis {0} uses spring-damper smoothing with a zero damping ratio."), FText::AsNumber(Axis)));
		}

		if (Axis >= NumShownAxes)
		{
			if (Parameter.InterpolationTime != DefaultParameter.InterpolationTime || Parameter.InterpolationType != DefaultParameter.InterpolationType || Parameter.DampingRatio != DefaultParameter.DampingRatio || Parameter.MaxSpeed != DefaultParameter.MaxSpeed)
			{
				Report(Validator, BlendSpace, BlendSpace_0033, FText::Format(LOCTEXT("SmoothingOnHiddenAxis", "Axis {0} has smoothing settings that differ from the defaults, but this blend space does not use the axis."), FText::AsNumber(Axis)));
			}
			continue;
		}

		// Without a smoothing time the filter passes the input through; damping is read by spring-damper smoothing only, max speed by spring-damper and exponential smoothing
		const bool bSmoothed = Parameter.InterpolationTime > 0.0f;
		const bool bReadsDampingRatio = bSmoothed && Parameter.InterpolationType == EFilterInterpolationType::BSIT_SpringDamper;
		const bool bReadsMaxSpeed = bSmoothed && (Parameter.InterpolationType == EFilterInterpolationType::BSIT_SpringDamper || Parameter.InterpolationType == EFilterInterpolationType::BSIT_ExponentialDecay);
		if (!bSmoothed && Parameter.InterpolationType != DefaultParameter.InterpolationType)
		{
			Report(Validator, BlendSpace, BlendSpace_0034, FText::Format(LOCTEXT("SmoothingTypeIgnored", "Axis {0} has no smoothing time, which ignores its smoothing type."), FText::AsNumber(Axis)));
		}
		if (!bReadsDampingRatio && Parameter.DampingRatio != DefaultParameter.DampingRatio)
		{
			Report(Validator, BlendSpace, BlendSpace_0034, FText::Format(LOCTEXT("DampingRatioIgnored", "Axis {0} has a damping ratio of {1}, which its smoothing settings ignore."), FText::AsNumber(Axis), FText::AsNumber(Parameter.DampingRatio)));
		}
		if (!bReadsMaxSpeed && Parameter.MaxSpeed != DefaultParameter.MaxSpeed)
		{
			Report(Validator, BlendSpace, BlendSpace_0034, FText::Format(LOCTEXT("MaxSpeedIgnored", "Axis {0} has a smoothing max speed of {1}, which its smoothing settings ignore."), FText::AsNumber(Axis), FText::AsNumber(Parameter.MaxSpeed)));
		}
	}

	if (BlendSpace.bAllowMeshSpaceBlending)
	{
		// Mesh-space blending needs at least one per-bone entry.
		const bool bHasPerBoneEntries = PerBoneBlendMode == EBlendSpacePerBoneBlendMode::ManualPerBoneOverride ? !ManualPerBoneOverrides.IsEmpty() : PerBoneBlendProfile.BlendProfile != nullptr && PerBoneBlendProfile.BlendProfile->GetNumBlendEntries() > 0;
		if (!bHasPerBoneEntries || BlendSpace.bContainsRotationOffsetMeshSpaceSamples)
		{
			Report(Validator, BlendSpace, BlendSpace_0035, LOCTEXT("MeshSpaceBlendingUnreachable", "Blend space has Allow Mesh Space Blending on but it cannot take effect: it needs per-bone smoothing entries and samples that are not mesh-space additives."));
		}
	}
}

void UAnimationValidator_BlendSpace::ValidateMirroring(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator)
{
	const TArray<FBlendSample>& Samples = BlendSpace.GetBlendSamples();
	TArray<FString> MirroredSamples;
	for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
	{
		if (Samples[SampleIndex].bMirror)
		{
			MirroredSamples.Add(DescribeSample(Samples[SampleIndex], SampleIndex).ToString());
		}
	}

	const UMirrorDataTable* MirrorDataTable = BlendSpace.MirrorDataTable;
	if (!MirroredSamples.IsEmpty() && MirrorDataTable == nullptr)
	{
		Report(Validator, BlendSpace, BlendSpace_0036, FText::Format(LOCTEXT("MirrorWithoutTable", "Blend space samples {0} are set to mirror but no mirror data table is set."), FText::FromString(FString::Join(MirroredSamples, TEXT(", ")))));
	}
	if (MirrorDataTable && MirroredSamples.IsEmpty())
	{
		Report(Validator, BlendSpace, BlendSpace_0037, LOCTEXT("TableWithoutMirror", "Blend space has a mirror data table set but no samples are marked as mirrored."));
	}

	const USkeleton* Skeleton = BlendSpace.GetSkeleton();
	if (MirrorDataTable && Skeleton)
	{
		const USkeleton* TableSkeleton = MirrorDataTable->Skeleton;
		if (!Skeleton->IsCompatibleForRuntime(TableSkeleton))
		{
			Report(Validator, BlendSpace, BlendSpace_0109, FText::Format(LOCTEXT("MirrorTableForeignSkeleton", "Mirror data table {0} has target skeleton {1}, which is not compatible with the blend space target skeleton {2}."), FText::FromName(MirrorDataTable->GetFName()), DescribeSkeleton(TableSkeleton), DescribeSkeleton(Skeleton)));
		}
	}
}

void UAnimationValidator_BlendSpace::ValidateSync(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator)
{
	const FMarkerSyncState SyncState = ComputeMarkerSyncState(BlendSpace);

	// If samples have markers but no leader, their patterns disagree.
	const bool bLeaderFound = BlendSpace.GetSampleIndexWithMarkers() != INDEX_NONE;
	const bool bMarkerSyncPossible = BlendSpace.bAllowMarkerBasedSync && SyncState.bAnySampleHasMarkers && bLeaderFound;
	if (BlendSpace.bAllowMarkerBasedSync && SyncState.bAnySampleHasMarkers && !bLeaderFound)
	{
		// Different marker names need one vocabulary; matching names need one shared cycle.
		if (SyncState.bVocabulariesDiffer)
		{
			Report(Validator, BlendSpace, BlendSpace_0038, FText::Format(LOCTEXT("MarkerVocabulariesDiffer", "Blend space samples' sync markers use different names, so no pattern matches and marker sync is off for the whole blend space: {0}. Give the markers one set of names."), FText::FromString(FString::Join(SyncState.MarkerPatternLines, TEXT("; ")))));
		}
		else
		{
			Report(Validator, BlendSpace, BlendSpace_0039, FText::Format(LOCTEXT("MarkerPatternsDiffer", "Blend space samples' sync markers do not share one pattern, so marker sync is off for the whole blend space: {0}."), FText::FromString(FString::Join(SyncState.MarkerPatternLines, TEXT("; ")))));
		}
	}

	if (BlendSpace.bShouldMatchSyncPhases && !bMarkerSyncPossible)
	{
		FText Reason;
		if (!BlendSpace.bAllowMarkerBasedSync)
		{
			Reason = LOCTEXT("MarkerSyncOff", "Allow Marker Based Sync is off");
		}
		else if (!SyncState.bAnySampleHasMarkers)
		{
			Reason = LOCTEXT("NoMarkers", "no sample animation carries sync markers");
		}
		else
		{
			Reason = LOCTEXT("PatternsDisagree", "the samples' marker patterns disagree");
		}
		Report(Validator, BlendSpace, BlendSpace_0040, FText::Format(LOCTEXT("MatchSyncPhasesWithoutMarkers", "Blend space has Match Sync Phases set but marker sync cannot run: {0}."), Reason));
	}

	// Markerless samples use normalized time when marker sync has a leader.
	// Without a leader, all samples use normalized time.
	const TArray<FBlendSample>& Samples = BlendSpace.GetBlendSamples();
	if (bMarkerSyncPossible)
	{
		if (!SyncState.MarkerlessSampleLines.IsEmpty())
		{
			Report(Validator, BlendSpace, BlendSpace_0041, FText::Format(LOCTEXT("MarkerlessSamples", "Blend space has {0} sample(s) whose animations have no sync markers set up while others do: {1}; they will follow normalized time inside the marker-synced blend."), FText::AsNumber(SyncState.MarkerlessSampleLines.Num()), FText::FromString(FString::Join(SyncState.MarkerlessSampleLines, TEXT(", ")))));
		}

		// A single-frame leader cannot advance markers, even when its weight is highest.
		for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
		{
			const FBlendSample& Sample = Samples[SampleIndex];
			if (Sample.bUseSingleFrameForBlending && BlendSpace.IsSampleValid(SampleIndex) && !Sample.Animation->AuthoredSyncMarkers.IsEmpty())
			{
				Report(Validator, BlendSpace, BlendSpace_0042, FText::Format(LOCTEXT("SingleFrameMarkerLeader", "Sample {0} uses Single Frame Blending but its animation contains sync markers; when its weight is highest it leads the marker sync with a frame that never advances."), DescribeSample(Sample, SampleIndex)));
			}
		}
	}

	int32 NumSamplesWithNotifies = 0;
	for (const FBlendSample& Sample : Samples)
	{
		NumSamplesWithNotifies += Sample.Animation && !Sample.Animation->Notifies.IsEmpty() ? 1 : 0;
	}

	if (BlendSpace.NotifyTriggerMode == ENotifyTriggerMode::None && NumSamplesWithNotifies > 0)
	{
		Report(Validator, BlendSpace, BlendSpace_0043, FText::Format(LOCTEXT("NotifiesWithoutMode", "Blend space Notify Trigger Mode is None while {0} sample animation(s) carry notifies; none fires from this blend space."), FText::AsNumber(NumSamplesWithNotifies)));
	}
}

const UClass* UAnimationValidator_BlendSpace::GetValidatedClass() const
{
	return UBlendSpace::StaticClass();
}

void UAnimationValidator_BlendSpace::ValidateAnimationAsset(UObject& InAsset, FDataValidationContext& InContext)
{
	Super::ValidateAnimationAsset(InAsset, InContext);

	UBlendSpace& BlendSpace = *CastChecked<UBlendSpace>(&InAsset);
	ValidateSamples(BlendSpace, *this);
	ValidateAxes(BlendSpace, *this);
	ValidateLayout(BlendSpace, *this);
	ValidateSmoothing(BlendSpace, *this);
	ValidateMirroring(BlendSpace, *this);
	ValidateSync(BlendSpace, *this);
}

#undef LOCTEXT_NAMESPACE
