// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

#define UE_API WAVEFORMEDITORWIDGETS_API

DECLARE_MULTICAST_DELEGATE_OneParam(FOnZoomRatioChanged, const float /* New Zoom Ratio */);

class FWaveformEditorZoomController
{
public:
	FWaveformEditorZoomController() = default;

	UE_API void ZoomIn();
	UE_API bool CanZoomIn() const;
	UE_API void ZoomOut();
	UE_API bool CanZoomOut() const;
	UE_API void ZoomByDelta(const float Delta);

	UE_API float GetZoomRatio() const;

	FOnZoomRatioChanged OnZoomRatioChanged;

private:
	UE_API void ApplyZoom();
	UE_API float ConvertZoomLevelToLogRatio() const;
	
	float ZoomLevelInitValue = 1.f;
	float ZoomLevel = ZoomLevelInitValue;
	float ZoomLevelStep = 2.f;
	const uint32 LogRatioBase = 100;
};

#undef UE_API
