// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Render/Upscaler/DisplayClusterUpscalerSettings.h"

class FSceneViewFamilyContext;
class FSceneViewFamily;
class FSceneView;

/**
 * nDisplay upscaling implementation.
 */
class FDisplayClusterUpscaler
{
public:
	/*
	* Setup all View Extensions of the upscaler to be enabled or disabled.
	* Must be called before GatherActiveExtensions() during the rendering pass setup.
	*
	* @param bEnable - (in) Enable or disable all ViewExtensions of this upscaler.
	*/
	static void SetupUpscalerViewExtensions(bool bEnabled);

	/**
	* Enable only necessary view extensions used by upscaler for these input settings.
	* Must be called before GatherActiveExtensions() during the rendering pass setup.
	* 
	* @param InUpscalerSettings - (in) the settings to apply for viewport
	*/
	static void SetupUpscalerViewExtensionsForSettings(const FDisplayClusterUpscalerSettings& InUpscalerSettings);

	/** Configure upscaler and viewfamily for ertain settings.
	* 
	* @param InUpscalerSettings - (in) the settings to apply for viewport
	* @param InScreenPercentage - (inj screen percentage of the viewport
	* @param InDPIScale         - (in) The DPI scale of the window
	* @param InOutViewFamily    - (in, out) The view family that will be configured.
	* @param InOutViews         - (in, out) The views in the family that will be configured.
	*/
	static FName PostConfigureViewFamily(
		const FDisplayClusterUpscalerSettings& InUpscalerSettings,
		const float InScreenPercentage,
		const float InDPIScale,
		FSceneViewFamilyContext& InOutViewFamily,
		const TArray<FSceneView*>& InOutViews);

	/**
	* Configure scene view for upscalers.
	* @param InUpscalerSettings - (in) the settings to apply for view
	* @param InOutViewFamily    - (in) ViewFamily that own this view.
	* @param InOutViews         - (in, out) The views that will be configured. 
	*/
	static void SetupSceneView(
		const FDisplayClusterUpscalerSettings& InUpscalerSettings,
		const FSceneViewFamily& InOutViewFamily,
		FSceneView& InOutView);
};
