// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LyraLatencyCalibrometerWidget.h"

#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LyraLatencyCalibrometerWidget)

namespace LyraLatencyCalibrometer
{
	const TCHAR* const EnabledCVarName = TEXT("input.latency.calibrometer");

	static int32 Enabled = 0;
	static FAutoConsoleVariableRef CVarEnabled(
		EnabledCVarName,
		Enabled,
		TEXT("Show the calibrometer widget: a square in the bottom-right of the screen that turns white while the test input key is held. 0 = hidden (default), 1 = shown."),
		ECVF_Default
	);

	bool IsEnabled()
	{
		return Enabled != 0;
	}

	// Edge length of the calibration square in pixels.
	static constexpr float DefaultSizePixels = 192.0f;
	static const TCHAR* SizeCVarName = TEXT("input.latency.calibrometer.Size");

	static float SizePixels = DefaultSizePixels;
	static FAutoConsoleVariableRef CVarSizePixels(
		SizeCVarName,
		SizePixels,
		TEXT("Edge length in pixels of the calibrometer square. Default is 192, non-positive values fall back to the default."),
		ECVF_Default
	);

	// Ignore a non-positive size so a bad CVar value can't collapse the square; fall back to the default instead.
	static float GetValidSize()
	{
		return SizePixels > 0.0f ? SizePixels : DefaultSizePixels;
	}

	// Lyra has no pre-existing "test" input action to piggyback on (unlike the InputSandbox screen-flash action),
	// so the driving key is named here.
	static FString TestKeyName = TEXT("LeftMouseButton");
	static FAutoConsoleVariableRef CVarTestKey(
		TEXT("input.latency.calibrometer.Key"),
		TestKeyName,
		TEXT("Name of the key that drives the calibrometer square (e.g. \"T\", \"SpaceBar\", \"Gamepad_FaceButton_Bottom\"). Applied when the player controller binds input, so a change takes effect on respawn/PIE restart."),
		ECVF_Default
	);

	FKey GetTestKey()
	{
		const FKey Key(*TestKeyName);
		return Key.IsValid() ? Key : EKeys::LeftMouseButton;
	}
}

TSharedRef<SWidget> ULyraLatencyCalibrometerWidget::RebuildWidget()
{
	const float CurrentSize = LyraLatencyCalibrometer::GetValidSize();

	// Outer box fills the viewport and pins the inner fixed-size box to the bottom-right corner.
	return SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		[
			SAssignNew(SizeBox, SBox)
			.WidthOverride(CurrentSize)
			.HeightOverride(CurrentSize)
			[
				SAssignNew(ColorImage, SImage)
				.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.ColorAndOpacity(FLinearColor::Black)
			]
		];
}

void ULyraLatencyCalibrometerWidget::SetActive(const bool bInActive)
{
	if (bActive == bInActive)
	{
		return;
	}

	bActive = bInActive;

	if (ColorImage.IsValid())
	{
		ColorImage->SetColorAndOpacity(bActive ? FLinearColor::White : FLinearColor::Black);
	}
}

void ULyraLatencyCalibrometerWidget::NativeConstruct()
{
	Super::NativeConstruct();

	IConsoleVariable* SizeCVar = IConsoleManager::Get().FindConsoleVariable(LyraLatencyCalibrometer::SizeCVarName);
	if (SizeCVar != nullptr)
	{
		SizeChangedHandle = SizeCVar->OnChangedDelegate().AddUObject(this, &ULyraLatencyCalibrometerWidget::OnSizeCVarChanged);
	}
}

void ULyraLatencyCalibrometerWidget::NativeDestruct()
{
	if (SizeChangedHandle.IsValid())
	{
		IConsoleVariable* SizeCVar = IConsoleManager::Get().FindConsoleVariable(LyraLatencyCalibrometer::SizeCVarName);
		if (SizeCVar != nullptr)
		{
			SizeCVar->OnChangedDelegate().Remove(SizeChangedHandle);
		}
		SizeChangedHandle.Reset();
	}

	Super::NativeDestruct();
}

void ULyraLatencyCalibrometerWidget::OnSizeCVarChanged(IConsoleVariable* Variable)
{
	ApplyCurrentSize();
}

void ULyraLatencyCalibrometerWidget::ApplyCurrentSize()
{
	if (SizeBox.IsValid())
	{
		const float CurrentSize = LyraLatencyCalibrometer::GetValidSize();
		SizeBox->SetWidthOverride(CurrentSize);
		SizeBox->SetHeightOverride(CurrentSize);
	}
}
