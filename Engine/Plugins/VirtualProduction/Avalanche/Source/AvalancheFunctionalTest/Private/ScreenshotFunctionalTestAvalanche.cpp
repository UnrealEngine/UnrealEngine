// Copyright Epic Games, Inc. All Rights Reserved.

#include "ScreenshotFunctionalTestAvalanche.h"
#include "DynamicResolutionState.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogScreenshotAvalanche, Log, All);

AScreenshotFunctionalTestAvalanche::AScreenshotFunctionalTestAvalanche(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, AntiAliasingOverride(TEXT("r.AntiAliasingMethod"))
	, AutoExposureOverride(TEXT("r.DefaultFeature.AutoExposure"))
	, MotionBlurOverride(TEXT("r.DefaultFeature.MotionBlur"))
	, MotionBlurQualityOverride(TEXT("r.MotionBlurQuality"))
	, ContactShadowsOverride(TEXT("r.ContactShadows"))
	, ScreenSpaceReflectionQualityOverride(TEXT("r.SSR.Quality"))
	, EyeAdaptationQualityOverride(TEXT("r.EyeAdaptationQuality"))
	, TonemapperGammaOverride(TEXT("r.TonemapperGamma"))
	, ScreenPercentageOverride(TEXT("r.ScreenPercentage"))
	, DynamicResTestScreenPercentageOverride(TEXT("r.DynamicRes.TestScreenPercentage"))
	, DynamicResOperationModeOverride(TEXT("r.DynamicRes.OperationMode"))
	, SecondaryScreenPercentageOverride(TEXT("r.SecondaryScreenPercentage.GameViewport"))
{
}

void AScreenshotFunctionalTestAvalanche::PrepareTest()
{
	// Apply Avalanche-compatible CVar overrides BEFORE base class setup
	// This prevents priority conflicts with Avalanche's custom viewport
	ApplyAvalancheRenderingOverrides();

	// Now call base class PrepareTest which sets up the entire screenshot test
	Super::PrepareTest();
}

void AScreenshotFunctionalTestAvalanche::RequestScreenshot()
{
	// Call base class to register instance delegate callback and flush rendering
	Super::RequestScreenshot();

	// CRITICAL FIX for PIE: Also register to the static delegate used by FEditorViewportClient
	// PIE uses FEditorViewportClient::ProcessScreenShots() which fires FScreenshotRequest::OnScreenshotCaptured() (static)
	// instead of UGameViewportClient::OnScreenshotCaptured() (instance) that base class registers to
	FScreenshotRequest::OnScreenshotCaptured().AddUObject(this, &AScreenshotFunctionalTestAvalanche::OnScreenShotCaptured);

	// Request the actual screenshot (base class only registers callbacks)
	FIntRect ViewRect = FIntRect(); // Empty ViewRect = entire render target
	FScreenshotRequest::RequestScreenshot(TEXT(""), /*bInShowUI*/ false, /*bAddUniqueSuffix*/ true, /*bHdrScreenshot*/ false, ViewRect);
}

void AScreenshotFunctionalTestAvalanche::OnScreenShotCaptured(int32 InSizeX, int32 InSizeY, const TArray<FColor>& InImageData)
{
	// Remove callback from BOTH delegates (instance and static)
	UGameViewportClient* GameViewportClient = AutomationCommon::GetAnyGameViewportClient();
	if (GameViewportClient)
	{
		GameViewportClient->OnScreenshotCaptured().RemoveAll(this);
	}
	FScreenshotRequest::OnScreenshotCaptured().RemoveAll(this);

	// Call parent implementation which handles the screenshot capture and comparison pipeline
	Super::OnScreenShotCaptured(InSizeX, InSizeY, InImageData);
}

void AScreenshotFunctionalTestAvalanche::ApplyAvalancheRenderingOverrides()
{
	// Check if we should disable noisy rendering features (same behavior as base class)
	if (ScreenshotOptions.bDisableNoisyRenderingFeatures)
	{
		// Disable anti-aliasing for deterministic rendering
		AntiAliasingOverride.SetOverride(0);

		// Disable auto-exposure
		AutoExposureOverride.SetOverride(0);

		// Disable motion blur
		MotionBlurOverride.SetOverride(0);
		MotionBlurQualityOverride.SetOverride(0);

		// Disable screen space reflections
		ScreenSpaceReflectionQualityOverride.SetOverride(0);

		// Disable contact shadows
		ContactShadowsOverride.SetOverride(0);

		// Disable eye adaptation
		EyeAdaptationQualityOverride.SetOverride(0);

		// Set fixed tonemapper gamma
		TonemapperGammaOverride.SetOverride(2.2f);
	}
	else if (ScreenshotOptions.bDisableTonemapping)
	{
		// Only disable eye adaptation and set gamma
		EyeAdaptationQualityOverride.SetOverride(0);
		TonemapperGammaOverride.SetOverride(2.2f);
	}

	// Force screen percentage to 100% for consistent results
	{
		// Completely disable dynamic resolution
		DynamicResTestScreenPercentageOverride.SetOverride(0);
		DynamicResOperationModeOverride.SetOverride(0);

		// Emit dynamic resolution state change events
		if (GEngine)
		{
			GEngine->EmitDynamicResolutionEvent(EDynamicResolutionStateEvent::EndFrame);
			GEngine->EmitDynamicResolutionEvent(EDynamicResolutionStateEvent::BeginFrame);
		}

		// Set screen percentage to 100%
		ScreenPercentageOverride.SetOverride(100.0f);
	}

	// Ignore High-DPI settings
	SecondaryScreenPercentageOverride.SetOverride(100.0f);
}
