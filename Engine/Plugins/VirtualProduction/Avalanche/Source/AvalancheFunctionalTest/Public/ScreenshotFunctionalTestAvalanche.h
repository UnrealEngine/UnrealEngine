// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "ScreenshotFunctionalTest.h"
#include "ScreenshotFunctionalTestAvalanche.generated.h"

/**
 * Screenshot functional test optimized for Avalanche (Motion Design) levels.
 *
 * This class works around two critical issues that prevent regular screenshot tests
 * from working correctly in Avalanche/Motion Design levels:
 *
 * 1. CVar Priority Conflicts:
 *    - Avalanche's custom viewport client (UAvaGameViewportClient) sets rendering CVars
 *      at Constructor/Code priority levels
 *    - Base AScreenshotFunctionalTest uses SetWithCurrentPriority() which cannot override
 *      Constructor-level CVars, causing 12 CVars to fail with priority errors
 *    - This class uses ECVF_SetByConsole priority to successfully override during test
 *
 * 2. PIE Screenshot Delegate Mismatch:
 *    - PIE uses FEditorViewportClient::ProcessScreenShots() which fires the static
 *      FScreenshotRequest::OnScreenshotCaptured() delegate
 *    - Base class only registers to the instance UGameViewportClient::OnScreenshotCaptured()
 *    - This class registers to BOTH delegates to support PIE and standalone execution
 *
 * Usage:
 *    Use this class instead of AScreenshotFunctionalTest when creating screenshot tests
 *    for Avalanche/Motion Design levels. It's only available when the Avalanche plugin
 *    is enabled.
 *
 * Note:
 *    CVars are NOT restored after test completion to avoid priority stickiness issues.
 *    Test-friendly values (AA=0, ScreenPercentage=100, MotionBlur=0) remain in place.
 */
UCLASS(Blueprintable, MinimalAPI, DisplayName = "Screenshot Functional Test Motion Design")
class AScreenshotFunctionalTestAvalanche : public AScreenshotFunctionalTest
{
	GENERATED_BODY()

public:
	AVALANCHEFUNCTIONALTEST_API AScreenshotFunctionalTestAvalanche(const FObjectInitializer& ObjectInitializer);

protected:
	// Override to set up CVars with explicit priority before base class setup
	AVALANCHEFUNCTIONALTEST_API virtual void PrepareTest() override;

	// Override to register to both instance and static screenshot delegates for PIE support
	AVALANCHEFUNCTIONALTEST_API virtual void RequestScreenshot() override;
	AVALANCHEFUNCTIONALTEST_API virtual void OnScreenShotCaptured(int32 InSizeX, int32 InSizeY, const TArray<FColor>& InImageData) override;

private:
	/**
	 * Helper struct to manage CVar overrides at Console priority.
	 * Note: CVars are NOT restored after test to avoid priority stickiness issues.
	 * Test-friendly values (AA=0, ScreenPercentage=100) are left in place.
	 */
	template<typename T>
	struct FScreenshotTestAvalancheCVarOverride
	{
		FScreenshotTestAvalancheCVarOverride() = default;

		FScreenshotTestAvalancheCVarOverride(const FString& InCVarName)
			: CVarName(InCVarName)
		{
		}

		void SetOverride(T NewValue)
		{
			IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName);
			if (CVar)
			{
				// Use Console priority to override Scalability/Constructor/Code settings
				// High enough to actually take effect, but won't be restored to avoid
				// priority stickiness (Console priority would prevent lower priorities from working)
				CVar->Set(NewValue, ECVF_SetByConsole);
			}
		}

	private:
		FString CVarName;
	};

	// CVar overrides managed with explicit priority
	FScreenshotTestAvalancheCVarOverride<int32> AntiAliasingOverride;
	FScreenshotTestAvalancheCVarOverride<int32> AutoExposureOverride;
	FScreenshotTestAvalancheCVarOverride<int32> MotionBlurOverride;
	FScreenshotTestAvalancheCVarOverride<int32> MotionBlurQualityOverride;
	FScreenshotTestAvalancheCVarOverride<int32> ContactShadowsOverride;
	FScreenshotTestAvalancheCVarOverride<int32> ScreenSpaceReflectionQualityOverride;
	FScreenshotTestAvalancheCVarOverride<int32> EyeAdaptationQualityOverride;
	FScreenshotTestAvalancheCVarOverride<float> TonemapperGammaOverride;
	FScreenshotTestAvalancheCVarOverride<float> ScreenPercentageOverride;
	FScreenshotTestAvalancheCVarOverride<int32> DynamicResTestScreenPercentageOverride;
	FScreenshotTestAvalancheCVarOverride<int32> DynamicResOperationModeOverride;
	FScreenshotTestAvalancheCVarOverride<float> SecondaryScreenPercentageOverride;

	// Apply Avalanche-compatible rendering overrides
	void ApplyAvalancheRenderingOverrides();
};
