// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyAnnotation.h"

#include "Algo/AllOf.h"
#include "Algo/IsSorted.h"
#include "Containers/BitArray.h"
#include "Serialization/Archive.h"
#include "UObject/SoftObjectPath.h"

#if WITH_EDITOR
#include "Animation/VariableFrameStrippingSettings.h"
#include "Interfaces/ITargetPlatform.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeBodyAnnotation)

namespace UE::RelativeBody::Private
{
	/** Whether there is exactly one point per edge node for every sample; the product is taken wide so bad counts cannot wrap into a match */
	static bool HasPointPerEdgeNode(int32 NumSamples, int32 NumPairPoints, int32 NumPoints)
	{
		return NumPairPoints > 0 && static_cast<int64>(NumPoints) == static_cast<int64>(NumSamples) * static_cast<int64>(NumPairPoints);
	}
}

bool FRelativeBodyAnnotation::IsValid() const
{
	const int32 NumNodes = Graph.Nodes.Num();
	const int32 NumPairPoints = Graph.EdgeNodes.Num();
	return NumPairPoints == 2 * Graph.Edges.Num()
		&& SampleTimes.Num() > 0
		&& Algo::IsSorted(SampleTimes)
		&& UE::RelativeBody::Private::HasPointPerEdgeNode(SampleTimes.Num(), NumPairPoints, SamplePairPoints.Num())
		&& Algo::AllOf(Graph.EdgeNodes, [NumNodes](const FRelativeBodyEdgeNodeData& EdgeNode) { return EdgeNode.NodeIndex >= 0 && EdgeNode.NodeIndex < NumNodes; });
}

bool FRelativeBodyAnnotation::SampleFrame(float Time, FRelativeBodyFrameData& OutFrame) const
{
	const int32 NumSamples = SampleTimes.Num();
	const int32 NumPairPoints = Graph.EdgeNodes.Num();
	if (NumSamples == 0 || !UE::RelativeBody::Private::HasPointPerEdgeNode(NumSamples, NumPairPoints, SamplePairPoints.Num()))
	{
		return false;
	}

	OutFrame.LocalPairPts.SetNumUninitialized(NumPairPoints);
	const auto CopySample = [this, &OutFrame, NumPairPoints](int32 SampleIndex)
	{
		FMemory::Memcpy(OutFrame.LocalPairPts.GetData(), &SamplePairPoints[SampleIndex * NumPairPoints], NumPairPoints * sizeof(FVector3f));
	};

	// Same search and arithmetic as FAttributeCurve::EvaluateToPtr with FRelativeBodyFrameDataBlend::Interpolate, so the result matches the attribute it replaces
	if (NumSamples < 2 || Time <= SampleTimes[0])
	{
		CopySample(0);
	}
	else if (Time < SampleTimes[NumSamples - 1])
	{
		int32 First = 1;
		int32 Count = NumSamples - 2;
		while (Count > 0)
		{
			const int32 Step = Count / 2;
			const int32 Middle = First + Step;
			if (Time >= SampleTimes[Middle])
			{
				First = Middle + 1;
				Count -= Step + 1;
			}
			else
			{
				Count = Step;
			}
		}

		const int32 FromIndex = First - 1;
		const float Diff = SampleTimes[First] - SampleTimes[FromIndex];
		if (Diff > 0.f)
		{
			const float Alpha = (Time - SampleTimes[FromIndex]) / Diff;
			const FVector3f* From = &SamplePairPoints[FromIndex * NumPairPoints];
			const FVector3f* To = From + NumPairPoints;
			for (int32 PointIndex = 0; PointIndex < NumPairPoints; ++PointIndex)
			{
				OutFrame.LocalPairPts[PointIndex] = FMath::Lerp(From[PointIndex], To[PointIndex], Alpha);
			}
		}
		else
		{
			CopySample(FromIndex);
		}
	}
	else
	{
		CopySample(NumSamples - 1);
	}
	return true;
}

#if WITH_EDITOR

void FRelativeBodyAnnotation::RemoveRedundantSamples()
{
	const int32 NumSamples = SampleTimes.Num();
	const int32 NumPairPoints = Graph.EdgeNodes.Num();
	if (!IsValid())
	{
		return;
	}

	const auto SameSample = [this, NumPairPoints](int32 A, int32 B)
	{
		for (int32 PointIndex = 0; PointIndex < NumPairPoints; ++PointIndex)
		{
			if (SamplePairPoints[A * NumPairPoints + PointIndex] != SamplePairPoints[B * NumPairPoints + PointIndex])
			{
				return false;
			}
		}
		return true;
	};

	// The same rule as FAttributeCurve::RemoveRedundantKeys, judged on the original samples: a sample equal to both its neighbours goes, and of two
	// identical samples left, the second goes
	TBitArray<> Keep(true, NumSamples);
	for (int32 SampleIndex = 1; SampleIndex + 1 < NumSamples; ++SampleIndex)
	{
		if (SameSample(SampleIndex - 1, SampleIndex) && SameSample(SampleIndex, SampleIndex + 1))
		{
			Keep[SampleIndex] = false;
		}
	}
	if (Keep.CountSetBits() == 2 && NumSamples >= 2 && SameSample(0, NumSamples - 1))
	{
		Keep[NumSamples - 1] = false;
	}
	if (Keep.CountSetBits() == NumSamples)
	{
		return;
	}

	TArray<float> KeptTimes;
	TArray<FVector3f> KeptPoints;
	KeptTimes.Reserve(Keep.CountSetBits());
	KeptPoints.Reserve(Keep.CountSetBits() * NumPairPoints);
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		if (Keep[SampleIndex])
		{
			KeptTimes.Add(SampleTimes[SampleIndex]);
			KeptPoints.Append(&SamplePairPoints[SampleIndex * NumPairPoints], NumPairPoints);
		}
	}
	SampleTimes = MoveTemp(KeptTimes);
	SamplePairPoints = MoveTemp(KeptPoints);
}

FRelativeBodyAnnotation FRelativeBodyAnnotation::Resample(int32 NumSamples) const
{
	if (NumSamples < 2 || SampleTimes.Num() < 2 || !IsValid())
	{
		return *this;
	}

	FRelativeBodyAnnotation Resampled;
	Resampled.Graph = Graph;
	Resampled.SampleTimes.Reserve(NumSamples);
	Resampled.SamplePairPoints.Reserve(NumSamples * Graph.EdgeNodes.Num());

	// The same arithmetic as UE::Anim::Attributes::ResampleAttributeCurve: the span is walked in double so the inner times do not drift over a long sequence
	const double SpanStart = SampleTimes[0];
	const double Span = static_cast<double>(SampleTimes.Last()) - SpanStart;
	FRelativeBodyFrameData Frame;
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		float Time = SampleTimes.Last();
		if (SampleIndex == 0)
		{
			Time = SampleTimes[0];
		}
		else if (SampleIndex < NumSamples - 1)
		{
			const double Alpha = static_cast<double>(SampleIndex) / static_cast<double>(NumSamples - 1);
			Time = static_cast<float>(SpanStart + (Alpha * Span));
		}
		SampleFrame(Time, Frame);
		Resampled.SampleTimes.Add(Time);
		Resampled.SamplePairPoints.Append(Frame.LocalPairPts);
	}
	return Resampled;
}

#endif // WITH_EDITOR

void URelativeBodyAnnotationData::Serialize(FArchive& Ar)
{
#if WITH_EDITOR
	// As UAnimSequence::Serialize strips its attribute curves: the cook writes a reduced copy and the full samples come back afterwards, so neither the
	// editor nor the DDC sees them stripped. Reference collectors reach here during the cook as well and would resample for nothing
	if (Ar.IsCooking() && Ar.IsSaving() && !Ar.IsObjectReferenceCollector())
	{
		const ITargetPlatform* CookingTarget = Ar.CookingTarget();
		const int32 NumStrippedSamples = GetStrippedSampleCount(CookingTarget ? CookingTarget->GetPlatformInfo().IniPlatformName : NAME_None);
		if (NumStrippedSamples != INDEX_NONE)
		{
			FRelativeBodyAnnotation Full = MoveTemp(Annotation);
			Annotation = Full.Resample(NumStrippedSamples);
			Super::Serialize(Ar);
			Annotation = MoveTemp(Full);
			return;
		}
	}
#endif
	Super::Serialize(Ar);
}

#if WITH_EDITOR

int32 URelativeBodyAnnotationData::GetStrippedSampleCount(FName PlatformName) const
{
	// The attribute curve this replaces was left alone up to four keys; bAllowFrameStripping carries the sequence-wide gates from the bake
	const int32 NumSamples = Annotation.SampleTimes.Num();
	if (!FrameStrippingSettings || !bAllowFrameStripping || PlatformName.IsNone() || NumSamples <= 4)
	{
		return INDEX_NONE;
	}

	const FAttributeFrameStrippingSettings* Settings = FrameStrippingSettings->ResolveAttributeSettings(FRelativeBodyFrameData::GetAttributeName());
	if (!Settings || !Settings->UseVariableFrameStripping.GetValueForPlatform(PlatformName))
	{
		return INDEX_NONE;
	}
	const int32 Rate = Settings->FrameStrippingRate.GetValueForPlatform(PlatformName);
	if (Rate < 2)
	{
		return INDEX_NONE;
	}

	// The attribute curve's target: one key kept per Rate, never fewer than two
	const int32 NumKept = FMath::Max(2, (NumSamples - 1) / Rate + 1);
	return NumKept < NumSamples ? NumKept : INDEX_NONE;
}

#endif // WITH_EDITOR

bool FRelativeBodyAnnotationRef::Serialize(FArchive& Ar)
{
	// Through a soft object path the saved path follows redirectors, the package records the reference for the cooker and the asset registry, and cooked
	// packages keep it in their soft object path table. Saving fixes the path up in place, so it is written back both ways. Only UObject archives implement
	// the operator; the attribute keys are only ever serialized by those
	FSoftObjectPath Path(Annotation);
	Ar << Path;
	Annotation = Path.GetAssetPath();
	Ar << Time;
	return true;
}

const FName& FRelativeBodyAnnotationRef::GetAttributeName()
{
	static const FName Name(TEXT("RelativeAnnotationRef"));
	return Name;
}
