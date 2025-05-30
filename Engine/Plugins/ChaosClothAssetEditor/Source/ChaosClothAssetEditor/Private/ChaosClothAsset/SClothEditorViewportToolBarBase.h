// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SCommonEditorViewportToolbarBase.h"

#define UE_API CHAOSCLOTHASSETEDITOR_API

/// Common code for toolbars in the Cloth Editor
class SChaosClothAssetEditorViewportToolBarBase : public SCommonEditorViewportToolbarBase
{
protected:
	UE_API TSharedRef<SWidget> GenerateClothViewportOptionsMenu() const;
	UE_API TSharedRef<SWidget> GenerateCameraSpeedSettingsMenu() const;
	UE_API float OnGetFOVValue() const;
	UE_API FText GetCameraSpeedLabel() const;
	UE_API float GetCamSpeedSliderPosition() const;
	UE_API void OnSetCamSpeed(float NewValue) const;
	UE_API FText GetCameraSpeedScalarLabel() const;
	UE_API float GetCamSpeedScalarBoxValue() const;
	UE_API void OnSetCamSpeedScalarBoxValue(float NewValue) const;
};

#undef UE_API
