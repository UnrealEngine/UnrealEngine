// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"

class FViewInfo;

// Returns whether any calibration material pass is enabled.
bool IsPostProcessVisualizeCalibrationMaterialEnabled(const FSceneView& View);

// Returns whether any calibration material pass is enabled.
const FMaterialRenderProxy* GetPostProcessVisualizeCalibrationMaterialProxy(const FViewInfo& View);
