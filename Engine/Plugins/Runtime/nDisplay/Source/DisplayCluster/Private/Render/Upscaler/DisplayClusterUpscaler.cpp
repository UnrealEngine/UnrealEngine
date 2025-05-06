// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/Upscaler/DisplayClusterUpscaler.h"

#include "IUpscalerModularFeature.h"

#include "Features/IModularFeatures.h"

#include "LegacyScreenPercentageDriver.h"
#include "SceneView.h"

using namespace UE::VirtualProduction;

namespace UE::DisplayCluster::Upscaler
{
	int32 GDisplayClusterRenderUpscaling_HideDisabledMethods = 1;
	static FAutoConsoleVariableRef CVarDisplayClusterRenderUpscaling_HideDisabledMethods(
		TEXT("nDisplay.render.upscaling.HideDisabledMethods"),
		GDisplayClusterRenderUpscaling_HideDisabledMethods,
		TEXT("Hide disabled upscaling methods (default = 1).\n")
		TEXT("0 - Show all upsccaling methods.\n"),
		ECVF_Default
	);

	static inline bool ShouldShowOnlyEnabledUpscalingMethods()
	{
		return GDisplayClusterRenderUpscaling_HideDisabledMethods!=0;
	}

	/** Iterate over all upscaler modular features. */
	static void ForeachUpscaler(TFunction<void(IUpscalerModularFeature&)>&& IteratorFunc)
	{
		static IModularFeatures& ModularFeatures = IModularFeatures::Get();

		ModularFeatures.LockModularFeatureList();
		{
			const TArray<IUpscalerModularFeature*> Extenders = ModularFeatures.GetModularFeatureImplementations<IUpscalerModularFeature>(IUpscalerModularFeature::ModularFeatureName);
			for (IUpscalerModularFeature* Extender : Extenders)
			{
				// Iterate over active upscalers
				if (Extender && (!ShouldShowOnlyEnabledUpscalingMethods() || Extender->IsFeatureEnabled()))
				{
					IteratorFunc(*Extender);
				}
			}
		}
		ModularFeatures.UnlockModularFeatureList();
	}

	/** Get global fraction. */
	static float GetGlobalScreenPercentage()
	{
		static const TConsoleVariableData<float>* CVarScreenPercentage = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.ScreenPercentage"));
		if (CVarScreenPercentage)
		{
			const float GlobalScreenPercentage = CVarScreenPercentage->GetValueOnGameThread() / 100.0f;
			if (GlobalScreenPercentage > 0)
			{
				return GlobalScreenPercentage;
			}
		}

		return 1.0f;
	}

	/** Check temporal upscaler CVar*/
	static bool IsTemporalUpscalerActive()
	{
		static const IConsoleVariable* CVarTemporalAAUpscaler = IConsoleManager::Get().FindConsoleVariable(TEXT("r.TemporalAA.Upscaler"));
		return CVarTemporalAAUpscaler && (CVarTemporalAAUpscaler->GetInt() != 0);
	}

	/** Temporal upscaler interface requires special AA method. */
	static bool SceneViewSupportsTemporalUpscaler(const FSceneView& InSceneView)
	{
		// check if current AA method legitable for temporal upscaler
		switch (InSceneView.AntiAliasingMethod)
		{
		case EAntiAliasingMethod::AAM_TSR:
		case EAntiAliasingMethod::AAM_TemporalAA: //@TODO check AAM_TemporalAA
			return true;

		default:
			break;
		}

		return false;
	}

	/** Get secondary screen percentage fraction. */
	static float GetSecondaryViewFraction(const float InDPIScale)
	{
		static IConsoleVariable* CVarCustomSecondaryScreenPercentage = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SecondaryScreenPercentage.GameViewport"), false);
		if (CVarCustomSecondaryScreenPercentage)
		{
			const float CustomSecondaryScreenPercentage = CVarCustomSecondaryScreenPercentage->GetFloat();
		if (CustomSecondaryScreenPercentage > 0.0)
		{
			// Override secondary resolution fraction with CVar.
			return FMath::Min(CustomSecondaryScreenPercentage / 100.0f, 1.0f);
		}
		}

#if WITH_EDITOR
			// Automatically compute secondary resolution fraction from DPI.
			// When in high res screenshot do not modify screen percentage based on dpi scale
			if (GIsEditor && !GIsHighResScreenshot)
			{
				static IConsoleVariable* CVarEditorViewportHighDPIPtr = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Editor.Viewport.HighDPI"));
				if (CVarEditorViewportHighDPIPtr && CVarEditorViewportHighDPIPtr->GetInt() == 0)
				{

					const float DPIDerivedResolutionFraction = FMath::Min(1.0f / InDPIScale, 1.0f);

					return DPIDerivedResolutionFraction;
				}
			}
#endif

		return 1.0f;
	}
};

void FDisplayClusterUpscaler::SetupSceneView(
	const FDisplayClusterUpscalerSettings& InUpscalerSettings,
	FSceneView& InOutView)
{
	using namespace UE::DisplayCluster::Upscaler;

	// Use custom AA methods
	switch (InUpscalerSettings.AntiAliasingMethod)
	{
	case EDisplayClusterUpscalerAntiAliasingMethod::FXAA:
		InOutView.AntiAliasingMethod = EAntiAliasingMethod::AAM_FXAA;
		break;

	case EDisplayClusterUpscalerAntiAliasingMethod::MSAA:
		InOutView.AntiAliasingMethod = EAntiAliasingMethod::AAM_MSAA;
		break;

	case EDisplayClusterUpscalerAntiAliasingMethod::None:
		InOutView.AntiAliasingMethod = EAntiAliasingMethod::AAM_None;
		break;

	case EDisplayClusterUpscalerAntiAliasingMethod::TAA:
		InOutView.AntiAliasingMethod = EAntiAliasingMethod::AAM_TemporalAA;
		break;

	case EDisplayClusterUpscalerAntiAliasingMethod::TSR:
		InOutView.AntiAliasingMethod = EAntiAliasingMethod::AAM_TSR;
		break;

	default:
		break;
	}

	// Custom upscaler should configure view for the settings
	ForeachUpscaler(
		[&](IUpscalerModularFeature& Upscaler)
		{
			if (Upscaler.GetName() == InUpscalerSettings.CustomUpscalerName)
			{
				Upscaler.SetupSceneView(InUpscalerSettings.CustomUpscalerSettings, InOutView);
			}
		});
}

FName FDisplayClusterUpscaler::PostConfigureViewFamily(
	const FDisplayClusterUpscalerSettings& InUpscalerSettings,
	const float InScreenPercentage,
	const float InDPIScale,
	FSceneViewFamilyContext& InOutViewFamily,
	const TArray<FSceneView*>& InOutViews)
{
	using namespace UE::DisplayCluster::Upscaler;

	// One view per viewfamily
	check(InOutViewFamily.Views.Num() == 1);
	check(InOutViewFamily.Views[0]);

#if WITH_EDITOR
	if (GIsEditor)
	{
		// Force enable view family show flag for HighDPI derived's screen percentage.
		InOutViewFamily.EngineShowFlags.ScreenPercentage = true;
	}
#endif

	// Force screen percentage show flag to be turned off if not supported.
	if (!InOutViewFamily.SupportsScreenPercentage())
	{
		InOutViewFamily.EngineShowFlags.ScreenPercentage = false;
	}

	if (!InOutViewFamily.EngineShowFlags.ScreenPercentage)
	{
		return NAME_None;
	}

	// If a screen percentage interface was set by dynamic resolution, then do nothing
	if (InOutViewFamily.GetScreenPercentageInterface() != nullptr)
	{
		return NAME_None;
	}

	FUpscalerModularFeatureParameters UpscalerParam;
	UpscalerParam.UpscalerScreenPercentage  = InScreenPercentage;
	UpscalerParam.SecondaryScreenPercentage = GetSecondaryViewFraction(InDPIScale);

	check(UpscalerParam.UpscalerScreenPercentage > 0.0f);
	check(UpscalerParam.SecondaryScreenPercentage > 0.0f);

	// Find  upscaler modular feature
	FName UpscalerName = NAME_None;
	ForeachUpscaler([&](IUpscalerModularFeature& Upscaler)
		{
			if (Upscaler.GetName() == InUpscalerSettings.CustomUpscalerName)
			{
				if (Upscaler.PostConfigureViewFamily(
					InUpscalerSettings.CustomUpscalerSettings, UpscalerParam,
					InOutViewFamily, InOutViews))
				{
					// Return upscaler name on success
					UpscalerName = Upscaler.GetName();
				}
			}
		});

	if (UpscalerName != NAME_None)
	{
		return UpscalerName;
	}

	// Can't use Custom upscalers, back to the AntiAliasing method.

	//@todo: logic below is in process/testing << need to discuss
	switch (InUpscalerSettings.AntiAliasingMethod)
	{
	case EDisplayClusterUpscalerAntiAliasingMethod::Default:
	case EDisplayClusterUpscalerAntiAliasingMethod::TSR:
		// We need to split the screen percentage if below 0.5 because TAA upscaling only works well up to 2x.
		{
			// Get global view fraction set by r.ScreenPercentage.
			const float GlobalScreenPercentage = GetGlobalScreenPercentage();

			// Adjust for global screen% in math bellow
			const float FinalResolutionFraction = UpscalerParam.UpscalerScreenPercentage * GlobalScreenPercentage;
			if (FinalResolutionFraction < 0.5f)
			{
				UpscalerParam.SecondaryScreenPercentage *= 2.0f * FinalResolutionFraction;

				// Adjust value for the global screen%. Expectations that the actual TSR_Fraction=0.5 
				UpscalerParam.UpscalerScreenPercentage = 0.5f / GlobalScreenPercentage;
			}
		}

		InOutViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(
			InOutViewFamily, UpscalerParam.UpscalerScreenPercentage));

		InOutViewFamily.SecondaryViewFraction = UpscalerParam.SecondaryScreenPercentage;
		break;

	// Don't use upscaling
	default:
		InOutViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(
			InOutViewFamily, 1.0f));

		InOutViewFamily.SecondaryViewFraction = UpscalerParam.SecondaryScreenPercentage;
		break;
	}

	// In any other cases use default upscaler
	return NAME_None;
}

void FDisplayClusterUpscaler::SetupUpscalerViewExtensions(bool bEnabled)
{
	using namespace UE::DisplayCluster::Upscaler;

	ForeachUpscaler(
		[&](IUpscalerModularFeature& Upscaler)
	{
			// By default use upscaler's rules for the editor viewports.
			Upscaler.SetupUpscalerViewExtensions(
				bEnabled, 
				/*/bEnableInEditorViewport*/ false);
		});
}

void FDisplayClusterUpscaler::SetupUpscalerViewExtensionsForSettings(const FDisplayClusterUpscalerSettings& InUpscalerSettings)
{
	using namespace UE::DisplayCluster::Upscaler;

	ForeachUpscaler(
		[&](IUpscalerModularFeature& Upscaler)
		{
			if (Upscaler.GetName() == InUpscalerSettings.CustomUpscalerName)
			{
				// Enable all necessary ViewExtension of this upscaler
				// DCRA preview in editor can use upscalers.
				Upscaler.SetupUpscalerViewExtensionsForSettings(
					InUpscalerSettings.CustomUpscalerSettings,
					/**bEnableInEditorViewport*/ true);
			}
			else
			{
				// Disable all ViewExtensions for all other upscalers
				Upscaler.SetupUpscalerViewExtensions(
					/**bEnabled*/ false, /**bEnableInEditorViewport*/ false);
			}
		});
}