// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"

class FViewInfo;

// Returns whether any calibration material pass is enabled.
bool IsPostProcessVisualizeCalibrationMaterialEnabled(const FSceneView& View);

// Returns whether any calibration material pass is enabled.
const FMaterialRenderProxy* GetPostProcessVisualizeCalibrationMaterialProxy(const FViewInfo& View);
