// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGSplitSplines.h"

#include "PCGContext.h"
#include "Data/PCGSplineData.h"
#include "Elements/PCGSplineIntersection.h"
#include "Elements/Metadata/PCGMetadataElementCommon.h"
#include "Helpers/PCGHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSplitSplines)

#define LOCTEXT_NAMESPACE "PCGSplitSplinesElement"

namespace PCGSplitSplineConstants
{
	const FName SplitInfoLabel = TEXT("SplitInfo");
}

namespace PCGSplitSpline
{
	void SplitSpline(const UPCGSplineData* Spline, UPCGSplineData* OutSplitSpline, TConstArrayView<FSplinePoint> SplinePoints, TConstArrayView<PCGMetadataEntryKey> SplinePointsEntryKeys, double StartKey, double EndKey)
	{
		check(Spline);
		check(OutSplitSpline);

		if (!Spline->IsClosed() && StartKey > EndKey)
		{
			double TempKey = StartKey;
			StartKey = EndKey;
			EndKey = TempKey;
		}

		TArray<FSplinePoint> SplitSplinePoints;
		TArray<int64> SplitSplinePointsEntryKeys;

		auto AddExistingControlPoint = [&SplitSplinePoints, &SplitSplinePointsEntryKeys, &SplinePoints, &SplinePointsEntryKeys](const int ControlPointIndex)
		{
			SplitSplinePoints.Add(SplinePoints[ControlPointIndex]);
			// Add metadata if needed, e.g. if the original data had entry keys.
			if (!SplinePointsEntryKeys.IsEmpty())
			{
				SplitSplinePointsEntryKeys.Add(SplinePointsEntryKeys[ControlPointIndex]);
			}
		};

		auto AddSplitPoint = [&OutSplitSpline, &SplitSplinePoints, &SplitSplinePointsEntryKeys, &Spline, &SplinePointsEntryKeys](const double Key, TEnumAsByte<ESplinePointType::Type> PointType, const double PreviousKey, const double NextKey)
		{
			check(Key >= PreviousKey && Key <= NextKey && PreviousKey <= NextKey);

			FSplinePoint SplitPoint;
			SplitPoint.InputKey = Key;
			SplitPoint.Position = Spline->SplineStruct.GetLocationAtSplineInputKey(Key, ESplineCoordinateSpace::Local);
			SplitPoint.ArriveTangent = Spline->SplineStruct.GetTangentAtSplineInputKey(Key, ESplineCoordinateSpace::Local);
			SplitPoint.LeaveTangent = SplitPoint.ArriveTangent;
			SplitPoint.Rotation = Spline->SplineStruct.GetQuaternionAtSplineInputKey(Key, ESplineCoordinateSpace::Local).Rotator();
			SplitPoint.Scale = Spline->SplineStruct.GetScaleAtSplineInputKey(Key);
			SplitPoint.Type = PointType;

			// The tangent is always computed from the original spline's perspective so we will assume the key range is always one.
			const double Ratio = (NextKey - PreviousKey) > UE_SMALL_NUMBER ? (Key - PreviousKey) / (NextKey - PreviousKey) : 0.5;
			SplitPoint.ArriveTangent *= Ratio;
			SplitPoint.LeaveTangent *= 1.0 - Ratio;

			SplitSplinePoints.Add(SplitPoint);

			// Add metadata if needed, e.g. if the original data had entry keys.
			if (!SplinePointsEntryKeys.IsEmpty())
			{
				PCGMetadataEntryKey& EntryKey = SplitSplinePointsEntryKeys.Add_GetRef(PCGInvalidEntryKey);
				Spline->WriteMetadataToEntry(Key, EntryKey, OutSplitSpline->MutableMetadata());
			}
		};

		auto GetPointTypeForTouchedPoint = [](TEnumAsByte<ESplinePointType::Type> FirstType) -> TEnumAsByte<ESplinePointType::Type>
		{
			if (FirstType == ESplinePointType::Curve ||
				FirstType == ESplinePointType::CurveClamped ||
				FirstType == ESplinePointType::CurveCustomTangent)
			{
				return ESplinePointType::CurveCustomTangent;
			}
			else
			{
				return FirstType;
			}
		};

		int FirstControlPointIndexInSegment = INDEX_NONE;
		int LastControlPointIndexInSegment = INDEX_NONE;

		for (int SplinePointIndex = 0; SplinePointIndex < SplinePoints.Num(); ++SplinePointIndex)
		{
			if (SplinePoints[SplinePointIndex].InputKey >= StartKey)
			{
				FirstControlPointIndexInSegment = SplinePointIndex;
				break;
			}
		}

		for (int SplinePointIndex = SplinePoints.Num() - 1; SplinePointIndex >= 0; --SplinePointIndex)
		{
			if (SplinePoints[SplinePointIndex].InputKey <= EndKey)
			{
				LastControlPointIndexInSegment = SplinePointIndex;
				break;
			}
		}

		if (FirstControlPointIndexInSegment == INDEX_NONE || LastControlPointIndexInSegment == INDEX_NONE)
		{
			// Invalid keys - unclear what caller is expecting
			ensure(false);
			return;
		}

		if (Spline->IsClosed() && EndKey <= StartKey) // allow for loop
		{
			LastControlPointIndexInSegment += SplinePoints.Num();
		}

		const double LoopKeyLength = Spline->IsClosed() ? Spline->GetLoopKeyOffset() : 1.0;

		const double FirstControlKey = SplinePoints[FirstControlPointIndexInSegment].InputKey;
		const double PreviousControlKey = FirstControlPointIndexInSegment > 0 ? SplinePoints[FirstControlPointIndexInSegment - 1].InputKey : FirstControlKey - LoopKeyLength;
		const double LastControlKey = SplinePoints[(LastControlPointIndexInSegment % SplinePoints.Num())].InputKey;
		const double NextControlKey = ((LastControlPointIndexInSegment + 1) % SplinePoints.Num() == 0) ? (LastControlKey + LoopKeyLength) : SplinePoints[((LastControlPointIndexInSegment + 1) % SplinePoints.Num())].InputKey;

		bool bNeedsStartTangentAdjustment = false;
		bool bNeedsEndTangentAdjustment = false;

		// Add left split point, prioritize existing control points when possible
		const double KeyEpsilon = 1.0e-6;

		const double StartKeyDeltaToPreviousControlPoint = StartKey - PreviousControlKey;
		const double StartKeyDeltaToFirstControlPoint = FirstControlKey - StartKey;

		if (StartKeyDeltaToPreviousControlPoint < KeyEpsilon)
		{
			if (StartKeyDeltaToPreviousControlPoint > 0) // otherwise point is already added in the control point loop
			{
				AddExistingControlPoint((FirstControlPointIndexInSegment + SplinePoints.Num() - 1) % SplinePoints.Num());
			}
		}
		else if (StartKeyDeltaToFirstControlPoint < KeyEpsilon)
		{
			// will be added by the control point loop
		}
		else
		{
			TEnumAsByte<ESplinePointType::Type> SplitPointType = GetPointTypeForTouchedPoint(SplinePoints[(FirstControlPointIndexInSegment + SplinePoints.Num() - 1) % SplinePoints.Num()].Type);
			AddSplitPoint(StartKey, SplitPointType, PreviousControlKey, FirstControlKey);
			bNeedsStartTangentAdjustment = true;
		}

		// Add control points that are taken as-is from the original spline points
		for (int ControlPointIndex = FirstControlPointIndexInSegment; ControlPointIndex <= LastControlPointIndexInSegment; ++ControlPointIndex)
		{
			AddExistingControlPoint(ControlPointIndex % SplinePoints.Num());
		}

		// Add right split point
		const double EndKeyDeltaToLastControlPoint = EndKey - LastControlKey;
		const double EndKeyDeltaToNextControlPoint = NextControlKey - EndKey;

		if (EndKeyDeltaToLastControlPoint < KeyEpsilon)
		{
			// will be already added by the control point loop
		}
		else if(EndKeyDeltaToNextControlPoint < KeyEpsilon)
		{
			AddExistingControlPoint((LastControlPointIndexInSegment + 1) % SplinePoints.Num());
		}
		else
		{
			TEnumAsByte<ESplinePointType::Type> SplitPointType = GetPointTypeForTouchedPoint(SplinePoints[LastControlPointIndexInSegment % SplinePoints.Num()].Type);
			AddSplitPoint(EndKey, SplitPointType, LastControlKey, NextControlKey);
			bNeedsEndTangentAdjustment = true;
		}

		// Adjust tangents if required
		if (SplitSplinePoints.Num() >= 2)
		{
			if (bNeedsStartTangentAdjustment)
			{
				const double Ratio = ((FirstControlKey - PreviousControlKey) > KeyEpsilon) ? (StartKey - PreviousControlKey) / (FirstControlKey - PreviousControlKey) : 0.0;
				FSplinePoint& FirstPreexistingPoint = SplitSplinePoints[1];
				FirstPreexistingPoint.ArriveTangent *= (1.0 - Ratio);
				FirstPreexistingPoint.Type = GetPointTypeForTouchedPoint(FirstPreexistingPoint.Type);
			}

			if (bNeedsEndTangentAdjustment)
			{
				const double Ratio = ((NextControlKey - LastControlKey) > KeyEpsilon) ? (EndKey - LastControlKey) / (NextControlKey - LastControlKey) : 1.0;
				FSplinePoint& LastPreexistingPoint = SplitSplinePoints[SplitSplinePoints.Num() - 2];
				LastPreexistingPoint.LeaveTangent *= Ratio;
				LastPreexistingPoint.Type = GetPointTypeForTouchedPoint(LastPreexistingPoint.Type);
			}
		}

		// Finally, mark all tangents as custom and reset the keys.
		for (int SPIndex = 0; SPIndex < SplitSplinePoints.Num(); ++SPIndex)
		{
			FSplinePoint& SplinePoint = SplitSplinePoints[SPIndex];
			SplinePoint.InputKey = static_cast<float>(SPIndex);
		}

		// Initialize data now
		OutSplitSpline->Initialize(SplitSplinePoints,
			/*bIsClosedLoop*/false,
			Spline->SplineStruct.GetTransform(),
			SplitSplinePointsEntryKeys);
	}

	void SplitSpline(const UPCGSplineData* Spline, UPCGSplineData* OutSplitSpline, double StartKey, double EndKey)
	{
		check(Spline);
		check(OutSplitSpline);

		TArray<FSplinePoint> SplinePoints = Spline->GetSplinePoints();
		TConstArrayView<PCGMetadataEntryKey> SplinePointsEntryKeys = Spline->GetConstVerticesEntryKeys();

		SplitSpline(Spline, OutSplitSpline, SplinePoints, SplinePointsEntryKeys, StartKey, EndKey);
	}
}

UPCGSplitSplinesSettings::UPCGSplitSplinesSettings()
{
	OutputOriginatingSplineIndex = FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyOutputSelector>(TEXT("OriginatingSplineIndex"), TEXT("Data"));
}

#if WITH_EDITOR
FName UPCGSplitSplinesSettings::GetDefaultNodeName() const
{
	return FName(TEXT("SplitSpline"));
}

FText UPCGSplitSplinesSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Split Spline");
}

EPCGChangeType UPCGSplitSplinesSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGSplitSplinesSettings, Mode) ||
		InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGSplitSplinesSettings, bUseConstant))
	{
		// This can change the output pin types, so we need a structural change
		ChangeType |= EPCGChangeType::Structural;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UPCGSplitSplinesSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Spline).SetRequiredPin();

	if(!bUseConstant && Mode != EPCGSplitSplineMode::ByPredicateOnControlPoints)
	{
		PinProperties.Emplace_GetRef(PCGSplitSplineConstants::SplitInfoLabel, EPCGDataType::Param).SetRequiredPin();
	}

	return PinProperties;
}

TArray<FPCGPinProperties> UPCGSplitSplinesSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Spline);

	return PinProperties;
}

FPCGElementPtr UPCGSplitSplinesSettings::CreateElement() const
{
	return MakeShared<FPCGSplitSplineElement>();
}

bool FPCGSplitSplineElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSplitSplineElement::Execute);

	const UPCGSplitSplinesSettings* Settings = Context->GetInputSettings<UPCGSplitSplinesSettings>();
	check(Settings);

	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData> SplitInfo = Context->InputData.GetInputsByPin(PCGSplitSplineConstants::SplitInfoLabel);
	const EPCGSplitSplineMode Mode = Settings->Mode;

	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	// Validate inputs:
	// If we are in the ByKey / ByDistance, we need to validate cardinality here
	if(!Settings->bUseConstant && Mode != EPCGSplitSplineMode::ByPredicateOnControlPoints)
	{
		if (SplitInfo.Num() != 1 && SplitInfo.Num() != Inputs.Num())
		{
			PCGLog::InputOutput::LogInvalidCardinalityError(PCGPinConstants::DefaultInputLabel, PCGSplitSplineConstants::SplitInfoLabel, Context);
			return true;
		}
	}

	// Goal: Cut the spline at specific key locations where these depend on the input data (fixed key; fixed distance; specified keys, specified distances, boolean predicate on control points)
	for (int InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& Input = Inputs[InputIndex];
		const UPCGSplineData* SplineData = Cast<UPCGSplineData>(Input.Data);

		// Input data isn't supported, just discard the original input
		if (!SplineData)
		{
			continue;
		}

		TArray<FSplinePoint> SplinePoints = SplineData->GetSplinePoints();

		if (SplinePoints.Num() < 2)
		{
			Outputs.Add(Input);
			continue;
		}

		TConstArrayView<PCGMetadataEntryKey> SplinePointsEntryKeys = SplineData->GetConstVerticesEntryKeys();
		check(SplinePoints.Num() == SplinePointsEntryKeys.Num() || SplinePointsEntryKeys.IsEmpty());

		// Build keys list
		TArray<double> SplitKeys;
		if (Mode == EPCGSplitSplineMode::ByPredicateOnControlPoints)
		{
			TArray<bool> Predicates;
			if (!PCGAttributeAccessorHelpers::ExtractAllValues(SplineData, Settings->Attribute, Predicates, Context))
			{
				Outputs.Add(Input);
				continue;
			}

			if (Predicates.Num() != SplinePoints.Num())
			{
				FPCGAttributePropertyInputSelector ResolvedAttribute = Settings->Attribute.CopyAndFixLast(SplineData);

				// Mismatch in predicate vs. the expected number of values
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MismatchInPredicateCardinality", "Property {0} is not a proper predicate for splitting the spline."), FText::FromName(ResolvedAttribute.GetAttributeName())), Context);
				Outputs.Add(Input);
				continue;
			}

			// @todo_pcg: Spline implementation assumption, i.e. that control points are on integer keys.
			for (int ControlPointIndex = 0; ControlPointIndex < Predicates.Num(); ++ControlPointIndex)
			{
				if (Predicates[ControlPointIndex])
				{
					SplitKeys.Add(static_cast<double>(ControlPointIndex));
				}
			}
		}
		else
		{
			TArray<double> Values;
			if (Settings->bUseConstant)
			{
				Values.Add(Settings->Constant);
			}
			else
			{
				int SplitInfoIndex = InputIndex % SplitInfo.Num();
				const UPCGData* SplitInfoData = SplitInfo[SplitInfoIndex].Data;

				if (!PCGAttributeAccessorHelpers::ExtractAllValues(SplitInfoData, Settings->Attribute, Values, Context))
				{
					Outputs.Add(Input);
					continue;
				}
			}

			if (Mode == EPCGSplitSplineMode::ByKey)
			{
				SplitKeys = MoveTemp(Values);
			}
			else if (Mode == EPCGSplitSplineMode::ByDistance)
			{
				Algo::Transform(Values, SplitKeys, [SplineData](const double& InValue) { return SplineData->SplineStruct.GetInputKeyAtDistanceAlongSpline(InValue); });
			}
			else if (Mode == EPCGSplitSplineMode::ByAlpha)
			{
				Algo::Transform(Values, SplitKeys, [SplineData](const double& InValue) { return SplineData->GetInputKeyAtAlpha(InValue); });
			}
			else
			{
				check(0); // Invalid mode
			}
		}

		const bool bIsClosed = SplineData->IsClosed();

		// Remove values that are outside of the spline
		const float FirstKey = SplinePoints.IsEmpty() ? 0.0f : SplinePoints[0].InputKey;
		const float LastKey = SplinePoints.IsEmpty() ? 1.0f : (SplinePoints.Last().InputKey + (bIsClosed ? SplineData->GetLoopKeyOffset() : 0.0f));

		// Closed loops should properly cut at key = 0 and up to the last key + 1.
		if (bIsClosed)
		{
			for (int SplitIndex = SplitKeys.Num() - 1; SplitIndex >= 0; --SplitIndex)
			{
				if (SplitKeys[SplitIndex] < FirstKey || SplitKeys[SplitIndex] > LastKey)
				{
					SplitKeys.RemoveAtSwap(SplitIndex);
				}
			}
		}
		else
		{
			for (int SplitIndex = SplitKeys.Num() - 1; SplitIndex >= 0; --SplitIndex)
			{
				// Implementation note: in open splines, there's no point in splitting at the first or last keys
				if (SplitKeys[SplitIndex] <= FirstKey || SplitKeys[SplitIndex] >= LastKey)
				{
					SplitKeys.RemoveAtSwap(SplitIndex);
				}
			}
		}

		// If there are no valid values, then there is nothing to do.
		if (SplitKeys.IsEmpty())
		{
			Outputs.Add(Input);
			continue;
		}

		// Sort values
		SplitKeys.Sort([](const double& A, const double& B) { return A < B; });

		const double KeyEpsilon = 1.0e-6f;

		// Remove duplicates/values too close to each other
		for (int SplitIndex = SplitKeys.Num() - 1; SplitIndex > 0; --SplitIndex)
		{
			if ((SplitKeys[SplitIndex] - SplitKeys[SplitIndex - 1] < KeyEpsilon) ||
				(bIsClosed && SplitIndex == SplitKeys.Num() - 1 && (LastKey - SplitKeys[SplitIndex]) < KeyEpsilon))
			{
				SplitKeys.RemoveAt(SplitIndex);
			}
		}

		// Once we've removed split keys that are outside their normal range, we'll add keys so we can process segments by pairs of segment keys.
		// For closed splines: we'll add a duplicate of the first key to the end of the range to do the full loop.
		// Note that it will mean that the segments will always start from a split point. [split key -> ... -> split key]
		// For open splines: we'll add a starting key (assumedly 0 in most cases) and a finishing key so we have proper segments [0 -> split key] ... [split key -> end]
		if (bIsClosed)
		{
			const double FirstSplitKey = SplitKeys[0];
			SplitKeys.Add(FirstSplitKey);
		}
		else
		{
			SplitKeys.Insert(SplinePoints[0].InputKey, 0);
			SplitKeys.Add(SplinePoints.Last().InputKey);
		}

		for (int CurrentSplitPair = 0; CurrentSplitPair < SplitKeys.Num() - 1; ++CurrentSplitPair)
		{
			const double StartKey = SplitKeys[CurrentSplitPair];
			const double EndKey = SplitKeys[CurrentSplitPair+1];

			UPCGSplineData* NewSplineData = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
			NewSplineData->InitializeFromData(SplineData);

			PCGSplitSpline::SplitSpline(SplineData, NewSplineData, SplinePoints, SplinePointsEntryKeys, StartKey, EndKey);

			// Write originating spline index if required
			if (Settings->bShouldOutputOriginatingSplineIndex)
			{
				const FName IndexAttributeName = Settings->OutputOriginatingSplineIndex.GetName();
				FPCGMetadataAttribute<int32>* OriginatingIndexAttribute = nullptr;

				if (FPCGMetadataDomain* OutputMetadataDomain = NewSplineData->MutableMetadata()->GetMetadataDomainFromSelector(Settings->OutputOriginatingSplineIndex))
				{
					OriginatingIndexAttribute = OutputMetadataDomain->FindOrCreateAttribute(IndexAttributeName, InputIndex, /*bAllowInterpolation=*/false);
				}

				if (!OriginatingIndexAttribute)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("FailedCreateIndexAttribute", "Failed to create the index attribute '{0}'."), FText::FromName(IndexAttributeName)), Context);
				}
			}
			
			Outputs.Add_GetRef(Input).Data = NewSplineData;
		}
	}

	return true;
}

EPCGElementExecutionLoopMode FPCGSplitSplineElement::ExecutionLoopMode(const UPCGSettings* InSettings) const
{
	const UPCGSplitSplinesSettings* Settings = Cast<UPCGSplitSplinesSettings>(InSettings);
	// @todo_pcg: Currently we don't have the concept of N:N or N:1 primary pins in the execution loop modes
	return (Settings && (Settings->bUseConstant || Settings->Mode == EPCGSplitSplineMode::ByPredicateOnControlPoints)) ? EPCGElementExecutionLoopMode::SinglePrimaryPin : EPCGElementExecutionLoopMode::NotALoop;
}

#undef LOCTEXT_NAMESPACE