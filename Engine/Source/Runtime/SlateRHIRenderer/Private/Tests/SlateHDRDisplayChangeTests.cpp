// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HDRHelper.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"

extern ENGINE_API void HDRSettingChangedSinkCallback();

// The first draw after a display change refreshes the RHI's HDR support, then the HDR settings that depend on it. Later draws do neither.
// GRHIIsHDREnabled shows whether the settings were updated, because with Engine only HDRSettingChangedSinkCallback writes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateHDRDisplayChangeTest, "Slate.RHIRenderer.HDR.DisplayChangeUpdatesSettingsOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::LowPriority | EAutomationTestFlags::EngineFilter)
bool FSlateHDRDisplayChangeTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* const AllowHDR = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowHDR"));
	IConsoleVariable* const EnableHDROutput = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.EnableHDROutput"));
	if (!TestNotNull(TEXT("r.AllowHDR"), AllowHDR) || !TestNotNull(TEXT("r.HDR.EnableHDROutput"), EnableHDROutput))
	{
		return false;
	}

	FSlateRenderer* const Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr;
	if (!Renderer || GUsingNullRHI || GRHIVendorId == 0)
	{
		AddInfo(TEXT("Rendering is not available; skipping."));
		return true;
	}

	const int32 PreviousAllowHDR = AllowHDR->GetInt();
	const int32 PreviousEnableHDROutput = EnableHDROutput->GetInt();
	const bool bSupportsHDROutput = GRHISupportsHDROutput;
	ON_SCOPE_EXIT
	{
		AllowHDR->SetWithCurrentPriority(PreviousAllowHDR);
		EnableHDROutput->SetWithCurrentPriority(PreviousEnableHDROutput);
		GRHISupportsHDROutput = bSupportsHDROutput;
		GRHIIsHDREnabled = !IsHDREnabled();
		HDRSettingChangedSinkCallback();
	};

	AllowHDR->SetWithCurrentPriority(1);
	EnableHDROutput->SetWithCurrentPriority(1);
	if (!IsHDRAllowed())
	{
		AddInfo(TEXT("The command line turns HDR off; skipping."));
		return true;
	}

	const auto Draw = [Renderer]()
	{
		FSlateRenderer::FScopedAcquireDrawBuffer DrawBuffer(*Renderer);
		Renderer->DrawWindows(DrawBuffer.GetDrawBuffer());
	};
	const auto ChangeDisplay = [Renderer]()
	{
		FDisplayMetrics DisplayMetrics;
		FSlateApplication::Get().GetDisplayMetrics(DisplayMetrics);
		Renderer->OnVirtualDesktopSizeChanged(DisplayMetrics);
	};

	ChangeDisplay();
	GRHIIsHDREnabled = !bSupportsHDROutput;
	Draw();
	TestEqual(TEXT("The first draw after a display change updates the HDR settings"), GRHIIsHDREnabled, bSupportsHDROutput);

	GRHIIsHDREnabled = !bSupportsHDROutput;
	Draw();
	TestEqual(TEXT("The next draw leaves the HDR settings alone"), GRHIIsHDREnabled, !bSupportsHDROutput);

	// Start from the wrong HDR support. The settings are only right if they are updated after the RHI has refreshed it.
	ChangeDisplay();
	FlushRenderingCommands(); // The render thread reads it for the previous draw
	GRHISupportsHDROutput = !bSupportsHDROutput;
	GRHIIsHDREnabled = !bSupportsHDROutput;
	Draw();
	if (GRHISupportsHDROutput == bSupportsHDROutput)
	{
		TestEqual(TEXT("The HDR settings follow the refreshed HDR support"), GRHIIsHDREnabled, bSupportsHDROutput);
	}
	else
	{
		AddInfo(TEXT("This RHI does not refresh its HDR support on a display change, so the order is not checked."));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
