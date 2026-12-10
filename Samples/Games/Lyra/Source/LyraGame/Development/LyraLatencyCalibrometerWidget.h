// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"

#include "LyraLatencyCalibrometerWidget.generated.h"

class IConsoleVariable;
class SBox;
class SImage;
class SWidget;
struct FKey;

namespace LyraLatencyCalibrometer
{
	/** Name of the CVar that toggles the calibrometer widget; subscribe to its OnChangedDelegate to react to runtime toggles. */
	extern const TCHAR* const EnabledCVarName;

	/** True while input.latency.calibrometer is non-zero. */
	bool IsEnabled();

	/** The key that drives the calibrometer, parsed from input.latency.calibrometer.Key; falls back to a default when the CVar names no valid key. */
	FKey GetTestKey();
}

/**
 * Code-only "calibrometer" widget: a fixed-size square anchored to the bottom-right of the screen.
 * Turns white while the test input key is held and black otherwise, so a camera filming the
 * screen alongside the input device can measure input-to-display latency.
 */
UCLASS()
class ULyraLatencyCalibrometerWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Sets the square color: white when active (input held), black when inactive. */
	void SetActive(const bool bInActive);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	/** Fired when input.latency.calibrometer.Size changes; re-applies the size live. */
	void OnSizeCVarChanged(IConsoleVariable* Variable);

	/** Applies the current (validated) CVar size to the live SizeBox. */
	void ApplyCurrentSize();

	TSharedPtr<SBox> SizeBox;
	TSharedPtr<SImage> ColorImage;
	FDelegateHandle SizeChangedHandle;
	bool bActive = false;
};
