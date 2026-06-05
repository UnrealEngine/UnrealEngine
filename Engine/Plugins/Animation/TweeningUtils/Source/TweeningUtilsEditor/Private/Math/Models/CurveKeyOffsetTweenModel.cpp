// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Models/CurveKeyOffsetTweenModel.h"

#include "CurveEditor.h"
#include "TweenSettings.h"
#include "Math/CurveBlending.h"
#include "Math/KeyBlendingFunctions.h"
#include "Math/UnrealMathUtility.h"

namespace UE::TweeningUtilsEditor
{
FCurveKeyOffsetTweenModel::FCurveKeyOffsetTweenModel(TAttribute<TWeakPtr<FCurveEditor>> InWeakCurveEditor)
	: WeakCurveEditor(MoveTemp(InWeakCurveEditor))
{}

void FCurveKeyOffsetTweenModel::StartBlendOperation()
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Get().Pin();
	ContiguousKeySelection = CurveEditor ? FContiguousKeyMapping(*CurveEditor) : FContiguousKeyMapping{};

	// Cache the display rate so key times (seconds) can be expressed as frame numbers during the drag.
	// Fall back to the default DisplayRate if the curve editor has no snap rate bound.
	if (CurveEditor && CurveEditor->InputSnapRateAttribute.IsSet())
	{
		const FFrameRate SnapRate = CurveEditor->InputSnapRateAttribute.Get();
		if (SnapRate.IsValid())
		{
			DisplayRate = SnapRate;
		}
	}

	OnStartBlend();
}

void FCurveKeyOffsetTweenModel::StopBlendOperation()
{
	ContiguousKeySelection.KeyMap.Empty(ContiguousKeySelection.KeyMap.Num());
}

double FCurveKeyOffsetTweenModel::TimeToFrame(double InTimeSeconds) const
{
	// InputSnapRate is the display frame rate (e.g. 30 fps), so seconds * fps == frame number.
	return InTimeSeconds * DisplayRate.AsDecimal();
}

void FCurveKeyOffsetTweenModel::BlendValues(float InNormalizedValue)
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Get().Pin();
	if (!CurveEditor)
	{
		return;
	}

	const float ScaledBlendValue = ScaleBlendValue(InNormalizedValue);
	TweeningUtilsEditor::BlendCurves_BySingleKey(*CurveEditor, ContiguousKeySelection,
		[this, ScaledBlendValue](
			const FCurveModelID&,
			const FContiguousKeyMapping::FContiguousKeysArray& AllBlendedKeys, const FContiguousKeys& CurrentBlendRange,
			int32 Index
		)
	{
		const FVector2d& CurrentKey = AllBlendedKeys.GetCurrent(CurrentBlendRange, Index);
		return ComputeBlendedValue(ScaledBlendValue, CurrentKey, TimeToFrame(CurrentKey.X));
	});
}

void FCurveNoiseTweenModel::OnStartBlend()
{
	// A fresh random offset into the noise field each drag => a different noise pattern every time.
	SeedOffset = FMath::FRandRange(0.0f, 10000.0f);
}

double FCurveNoiseTweenModel::ComputeBlendedValue(double InScaledBlendValue, const FVector2d& InCurrentKey, double InFrameNumber) const
{
	const UTweenSettings* Settings = GetDefault<UTweenSettings>();
	return TweeningUtils::Blend_ToNoise(
		InScaledBlendValue, InCurrentKey, InFrameNumber,
		Settings->NoiseFrequency, Settings->NoiseAmplitude, SeedOffset
		);
}

double FCurveWaveTweenModel::ComputeBlendedValue(double InScaledBlendValue, const FVector2d& InCurrentKey, double InFrameNumber) const
{
	const UTweenSettings* Settings = GetDefault<UTweenSettings>();
	// Express the period (in seconds) in frames so the wave matches the requested frequency at the current frame rate.
	const double PeriodFrames = TimeToFrame(Settings->WavePeriodSeconds);
	return TweeningUtils::Blend_ToWave(
		InScaledBlendValue, InCurrentKey, InFrameNumber,
		PeriodFrames, Settings->WaveFrequencyOffset, Settings->WaveAmplitude
		);
}
}
