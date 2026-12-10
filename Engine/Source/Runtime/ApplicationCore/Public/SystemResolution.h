// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericWindow.h"

#define UE_API APPLICATIONCORE_API

struct FSystemResolution
{
	int32 ResX = 0;
	int32 ResY = 0;
	EWindowMode::Type WindowMode = EWindowMode::Windowed;
	int32 MonitorIndex = -1;
	bool bForceRefresh = false;

	static UE_API void SetMonitorIndex(int32 MonitorIndex);

	// Helper function for changing system resolution via the r.setres console command
	// This function will set r.setres, which will trigger a resolution change later on
	// when the console variable sinks are called
	static UE_API void RequestResolutionChange(int32 InResX, int32 InResY, EWindowMode::Type InWindowMode);

	UE_API void ForceRefresh();

	// Reads r.SetRes and r.SetRes.MonitorIndex for the application's resolution sink; false if r.SetRes doesn't parse
	static UE_API bool GetRequestedResolution(uint32& OutResX, uint32& OutResY, EWindowMode::Type& InOutWindowMode, int32& OutMonitorIndex);

	// Parses "1280x720" with an optional w, wf or f suffix; the window mode is kept without one
	static UE_API bool ParseResolution(const TCHAR* InResolution, uint32& OutResX, uint32& OutResY, EWindowMode::Type& InOutWindowMode);
};

UE_API extern FSystemResolution GSystemResolution;

#undef UE_API
