// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"

struct FInstancedPropertyBag;

class FSceneViewFamilyContext;
class FSceneViewFamily;
class FSceneView;

namespace UE::VirtualProduction
{
	/**
	* The upscaler modular feature parameters.
	*/
	struct FUpscalerModularFeatureParameters
	{
		// Upscaler screen percentage vaue.
		float UpscalerScreenPercentage = 1.0f;

		// Secondary screen percentage value.
		float SecondaryScreenPercentage = 1.0f;
	};

	/**
	 * Interface for a modular feature of a Upscaler.
	 *
	 * This interface provides a way to interact with the upscaler without requiring the presence
	 * of their specific plugins. It allows modular features to be integrated and accessed within the
	 * rendering pipeline in a flexible and decoupled manner.
	 *
	 * Classes implementing this interface can define custom behavior and settings for Scene View Extensions
	 * while maintaining compatibility with other parts of the Unreal Engine system.
	 */
	class IUpscalerModularFeature
		: public IModularFeature
	{
	public:
		virtual ~IUpscalerModularFeature() = default;

		/** The unique modular feature name. */
		static constexpr const TCHAR* ModularFeatureName = TEXT("UpscalerModularFeature");

	public:
		/**
		 * Returns the unique identifier name for this feature.
		 */
		virtual const FName& GetName() const = 0;

		/**
		 * Gets the display name shown in the UI.
		 */
		virtual const FText& GetDisplayName() const = 0;

		/**
		 * Returns a hint text for the feature.
		 */
		virtual const FText& GetTooltipText() const = 0;

	public:
		/**
		 * Determines whether the feature is currently enabled and available for use.
		 * This can depend on config, platform, or runtime logic.
		 */
		virtual bool IsFeatureEnabled() const = 0;

		/**
		* Setup all View Extensions of the upscaler to be enabled or disabled.
		* Must be called before GatherActiveExtensions() during the rendering pass setup.
		*
		* @param bEnable                 - (in) Enable or disable all ViewExtensions of this upscaler.
		* @param bEnableInEditorViewport - (in) Makes this upscaler's ViewExtensions work in the editor's viewports
		*/
		virtual void SetupUpscalerViewExtensions(const bool bEnable, const bool bEnableInEditorViewport) = 0;

		/**
		* Enable only necessary view extensions used by upscaler for these input settings.
		* Must be called before GatherActiveExtensions() during the rendering pass setup.
		*
		* @param InUpscalerSettings      - (in) The upscaler settings which we want to use. Enables only necessary ViewExtensions.
		* @param bEnableInEditorViewport - (in) Makes this upscaler's ViewExtensions work in the editor's viewports
		*
		* @return true if the settings can be used and upscaler is enabled
		*/
		virtual bool SetupUpscalerViewExtensionsForSettings(const FInstancedPropertyBag& InUpscalerSettings, const bool bEnableInEditorViewport) = 0;

		/**
		* Get default settings for this upscaler
		*
		* @param OuUpscalerSettings - (out) default settings
		*
		* @param return true if successed.
		*/
		virtual bool GetSettings(FInstancedPropertyBag& OuUpscalerSettings) const
		{
			return false;
		}

		/**
		* Reset all stored per-view settings to default values
		* The settings that was stored by the function PostConfigureViewFamily()
		*
		* @param return true if successed.
		*/
		virtual void ResetSettings()
		{
		}

		/**
		* Setup SceneView for this upscaler.
		* Upscalers should configure the view properties (e.g. AntiAliasingMethod) for their rendering pipeline (temporal/spatial/etc.).
		*
		* @param InUpscalerSettings - (in) upscaler settings which we want to use. This settings should be associated with the InOutViews.
		* @param InViewFamily       - (in) ViewFamily that own this view.
		* @param InOutView          - (in) scene view to that will be configured.
		*/
		virtual void SetupSceneView(
			const FInstancedPropertyBag& InUpscalerSettings,
			const FSceneViewFamily& InViewFamily,
			FSceneView& InOutView) = 0;

		/**
		* Configure ViewFamily and it Views for specific settings and use these settings for the views.
		* Note: Expected that these parameters should be configured:
		*   InOutViewFamily.SetScreenPercentageInterface();
		*   InOutViewFamily.SecondaryViewFraction;
		* 241300
		* Some features from the settings may require additional customization in the view family or view structures.
		*
		* @param InUpscalerSettings - (in) upscaler settings which we want to use. This settings should be associated with the InOutViews.
		* @param InUpscalerParam    - (in) upscaler parameters that is used to configure view family.
		* @param InOutViewFamily    - (in, out) The view family that will be configured.
		* @param InOutViews         - (in, out) The views in the family that will be configured.
		*/
		virtual bool PostConfigureViewFamily(
			const FInstancedPropertyBag& InUpscalerSettings,
			const FUpscalerModularFeatureParameters& InUpscalerParam,
			FSceneViewFamilyContext& InOutViewFamily,
			const TArray<FSceneView*>& InOutViews) = 0;
	};
};
