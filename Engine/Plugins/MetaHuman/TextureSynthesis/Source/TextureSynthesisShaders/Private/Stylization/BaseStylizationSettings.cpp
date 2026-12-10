// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/BaseStylizationSettings.h"
#include "Stylization/BaseStylizationSettingsPrivate.h"

namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
bool InRange(double Value, double Minimum, double Maximum)
{
	return FMath::IsFinite(Value) && Minimum <= Value && Value <= Maximum;
}
}

bool FBaseStylizationSettings::Validate(FString& OutError) const
{
	using namespace Private;
	// Ranges of techniques.py TECHNIQUES['multiscale'] and the color-area scale.
	if (!InRange(Multiscale.RemoveFine, 0.0, 4.0))
	{
		OutError = TEXT("Fine-detail removal must be between 0.0 and 4.0.");
		return false;
	}
	if (!InRange(Multiscale.RemoveMedium, 0.0, 4.0))
	{
		OutError = TEXT("Medium-detail removal must be between 0.0 and 4.0.");
		return false;
	}
	if (Multiscale.SmallRadius < 1 || Multiscale.SmallRadius > 32)
	{
		OutError = TEXT("Fine scale must be between 1.0 and 32.0.");
		return false;
	}
	if (Multiscale.LargeRadius < 2 || Multiscale.LargeRadius > 128)
	{
		OutError = TEXT("Medium scale must be between 2.0 and 128.0.");
		return false;
	}
	if (Multiscale.SmallRadius >= Multiscale.LargeRadius)
	{
		OutError = TEXT("Medium scale must be larger than fine scale.");
		return false;
	}
	if (!InRange(Multiscale.GuideSigma, 0.0, 16.0))
	{
		OutError = TEXT("Guide blur must be between 0.0 and 16.0.");
		return false;
	}
	if (!InRange(Multiscale.Epsilon, 0.000001, 0.1))
	{
		OutError = TEXT("Guide regularization must be between 1e-06 and 0.1.");
		return false;
	}
	if (!InRange(PreservationSigma, 1.0, 128.0))
	{
		OutError = TEXT("Color-area scale must be between 1.0 and 128.0 pixels.");
		return false;
	}
	return true;
}

FResolvedMultiscale Resolve(const FMultiscaleSettings& Settings)
{
	// The app's apply_multiscale (multiscale.py): expand both scales together to preserve their ordering, and clamp the
	// removals to full removal. Python's round rounds halves to even.
	FResolvedMultiscale Resolved;
	Resolved.bBypass = Settings.RemoveFine == 0.0f && Settings.RemoveMedium == 0.0f;
	Resolved.SmoothingScale = FMath::Max3(1.0, static_cast<double>(Settings.RemoveFine), static_cast<double>(Settings.RemoveMedium));
	Resolved.SmallRadius = static_cast<int32>(FMath::RoundHalfToEven(Settings.SmallRadius * Resolved.SmoothingScale));
	Resolved.LargeRadius = static_cast<int32>(FMath::RoundHalfToEven(Settings.LargeRadius * Resolved.SmoothingScale));
	Resolved.Epsilon = static_cast<float>(Settings.Epsilon * Resolved.SmoothingScale * Resolved.SmoothingScale);
	Resolved.RemoveFine = FMath::Min(Settings.RemoveFine, 1.0f);
	Resolved.RemoveMedium = FMath::Min(Settings.RemoveMedium, 1.0f);
	Resolved.GuideSigma = Settings.GuideSigma;
	return Resolved;
}
}
