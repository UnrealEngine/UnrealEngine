// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessVisualizeCalibrationMaterial.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "EngineGlobals.h"
#include "SceneView.h"
#include "SceneRendering.h"

static bool IsPostProcessVisualizeCalibrationColorMaterialEnabled(const FSceneView& View)
{
	return View.Family->EngineShowFlags.As<FVisualizeShowFlags>().VisualizeCalibrationColor && View.CurrentVisualizeCalibrationColorMaterialName != NAME_None;
}

static bool IsPostProcessVisualizeCalibrationGrayscaleMaterialEnabled(const FSceneView& View) 
{
	return View.Family->EngineShowFlags.As<FVisualizeShowFlags>().VisualizeCalibrationGrayscale && View.CurrentVisualizeCalibrationGrayscaleMaterialName != NAME_None;
}

static bool IsPostProcessVisualizeCalibrationCustomMaterialEnabled(const FSceneView& View)
{
	return View.Family->EngineShowFlags.As<FVisualizeShowFlags>().VisualizeCalibrationCustom && View.CurrentVisualizeCalibrationCustomMaterialName != NAME_None;
}

bool IsPostProcessVisualizeCalibrationMaterialEnabled(const FSceneView& View)
{
	return (IsPostProcessVisualizeCalibrationColorMaterialEnabled(View) || IsPostProcessVisualizeCalibrationGrayscaleMaterialEnabled(View) || IsPostProcessVisualizeCalibrationCustomMaterialEnabled(View));
}

// Returns whether the Calibration custom material pass needs to render on screen.
const FMaterialRenderProxy* GetPostProcessVisualizeCalibrationMaterialProxy(const FViewInfo& View)
{
	if (IsPostProcessVisualizeCalibrationColorMaterialEnabled(View))
	{
		return View.GetPostProcessRenderInputs().VisualizeCalibrationColorMaterial.MaterialProxy;
	}
	else if (IsPostProcessVisualizeCalibrationGrayscaleMaterialEnabled(View))
	{
		return View.GetPostProcessRenderInputs().VisualizeCalibrationGrayscaleMaterial.MaterialProxy;
	}
	else if (IsPostProcessVisualizeCalibrationCustomMaterialEnabled(View))
	{
		return View.GetPostProcessRenderInputs().VisualizeCalibrationCustomMaterial.MaterialProxy;
	}

	return nullptr;
}
