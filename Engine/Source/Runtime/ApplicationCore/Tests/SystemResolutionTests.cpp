// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "HAL/PlatformMisc.h"
#include "Misc/ScopeExit.h"
#include "SystemResolution.h"
#include "TestHarness.h"
#include "TestMacros/ExpectedLogs.h"

// FSystemResolution moved from Engine to ApplicationCore for layer 1, which has no Engine. This test runs without Engine
// and pins what an application's resolution sink relies on: a requested resolution reads back as it was requested, and
// the r.SetRes text format parses as before.

TEST_CASE("ApplicationCore::SystemResolution::ParseResolution", "[ApplicationCore][SystemResolution]")
{
	uint32 ResX = 0;
	uint32 ResY = 0;
	EWindowMode::Type WindowMode = EWindowMode::Windowed;

	SECTION("A window mode suffix sets the mode")
	{
		CHECK(FSystemResolution::ParseResolution(TEXT("1920x1080f"), ResX, ResY, WindowMode));
		CHECK((ResX == 1920 && ResY == 1080 && WindowMode == EWindowMode::Fullscreen));

		CHECK(FSystemResolution::ParseResolution(TEXT(" 1280X720WF "), ResX, ResY, WindowMode));
		CHECK((ResX == 1280 && ResY == 720 && WindowMode == EWindowMode::WindowedFullscreen));

		CHECK(FSystemResolution::ParseResolution(TEXT("800x600w"), ResX, ResY, WindowMode));
		CHECK((ResX == 800 && ResY == 600 && WindowMode == EWindowMode::Windowed));
	}

	SECTION("Without a suffix the window mode is kept")
	{
		WindowMode = EWindowMode::Fullscreen;
		CHECK(FSystemResolution::ParseResolution(TEXT("640x480"), ResX, ResY, WindowMode));
		CHECK((ResX == 640 && ResY == 480 && WindowMode == EWindowMode::Fullscreen));
	}

	SECTION("Text that is not a resolution changes nothing")
	{
		ResX = 1;
		ResY = 2;
		CHECK_FALSE(FSystemResolution::ParseResolution(TEXT(""), ResX, ResY, WindowMode));
		CHECK_FALSE(FSystemResolution::ParseResolution(TEXT("2"), ResX, ResY, WindowMode));
		CHECK_FALSE(FSystemResolution::ParseResolution(TEXT("1920xabc"), ResX, ResY, WindowMode));
		CHECK((ResX == 1 && ResY == 2 && WindowMode == EWindowMode::Windowed));
	}
}

TEST_CASE("ApplicationCore::SystemResolution::RequestedResolution", "[ApplicationCore][SystemResolution]")
{
	// In this executable nothing has set r.SetRes, so it is still at constructor priority, and RequestResolutionChange
	// (which keeps the current priority) makes the console manager log a note. In an application, ini or user settings
	// have set it by then.
	EXPECT_LOG_ANY(LogConsoleManager, Display, TEXT("Set By Constructor"));

	uint32 OriginalResX = 0;
	uint32 OriginalResY = 0;
	EWindowMode::Type OriginalWindowMode = EWindowMode::Windowed;
	int32 OriginalMonitorIndex = -1;
	REQUIRE(FSystemResolution::GetRequestedResolution(OriginalResX, OriginalResY, OriginalWindowMode, OriginalMonitorIndex));

	const FSystemResolution OriginalResolution = GSystemResolution;
	ON_SCOPE_EXIT
	{
		FSystemResolution::RequestResolutionChange(OriginalResX, OriginalResY, OriginalWindowMode);
		FSystemResolution::SetMonitorIndex(OriginalMonitorIndex);
		GSystemResolution = OriginalResolution;
	};

	uint32 ResX = 0;
	uint32 ResY = 0;
	EWindowMode::Type WindowMode = EWindowMode::Windowed;
	int32 MonitorIndex = -1;

	SECTION("A requested resolution reads back as requested")
	{
		FSystemResolution::RequestResolutionChange(1920, 1080, EWindowMode::WindowedFullscreen);
		FSystemResolution::SetMonitorIndex(2);
		REQUIRE(FSystemResolution::GetRequestedResolution(ResX, ResY, WindowMode, MonitorIndex));
		CHECK((ResX == 1920 && ResY == 1080 && WindowMode == EWindowMode::WindowedFullscreen && MonitorIndex == 2));
	}

	SECTION("Fullscreen reads back as windowed fullscreen where the platform has no true fullscreen")
	{
		FSystemResolution::RequestResolutionChange(800, 600, EWindowMode::Fullscreen);
		REQUIRE(FSystemResolution::GetRequestedResolution(ResX, ResY, WindowMode, MonitorIndex));
		CHECK(WindowMode == (FPlatformMisc::FullscreenSameAsWindowedFullscreen() ? EWindowMode::WindowedFullscreen : EWindowMode::Fullscreen));
	}

	SECTION("ForceRefresh requests the current resolution again and flags the next sink")
	{
		GSystemResolution.ResX = 640;
		GSystemResolution.ResY = 480;
		GSystemResolution.WindowMode = EWindowMode::Windowed;
		GSystemResolution.MonitorIndex = 1;
		GSystemResolution.bForceRefresh = false;

		GSystemResolution.ForceRefresh();

		CHECK(GSystemResolution.bForceRefresh);
		REQUIRE(FSystemResolution::GetRequestedResolution(ResX, ResY, WindowMode, MonitorIndex));
		CHECK((ResX == 640 && ResY == 480 && WindowMode == EWindowMode::Windowed && MonitorIndex == 1));
	}
}

#endif // WITH_LOW_LEVEL_TESTS
