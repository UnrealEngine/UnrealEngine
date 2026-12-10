// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SystemResolution.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"

/** System resolution instance */
FSystemResolution GSystemResolution;

static FAutoConsoleVariable CVarSystemResolution(
	TEXT("r.SetRes"),
	TEXT("1280x720w"),
	TEXT("Set the display resolution for the current game view. Has no effect in the editor.\n")
	TEXT("e.g. 1280x720w for windowed\n")
	TEXT("     1920x1080f for fullscreen\n")
	TEXT("     1920x1080wf for windowed fullscreen\n")
);

static FAutoConsoleVariable CVarMonitorIndex(
	TEXT("r.SetRes.MonitorIndex"),
	-1,
	TEXT("Set the monitor to be used by r.SetRes. Has no effect in the editor.\n")
	TEXT("-1 for legacy behavior")
);

void FSystemResolution::SetMonitorIndex(int32 MonitorIndex)
{
	CVarMonitorIndex->Set(MonitorIndex);
}

// Helper function for changing system resolution via the r.setres console command
void FSystemResolution::RequestResolutionChange(int32 InResX, int32 InResY, EWindowMode::Type InWindowMode)
{
	if (FPlatformMisc::FullscreenSameAsWindowedFullscreen() && (InWindowMode == EWindowMode::Fullscreen))
	{
		InWindowMode = EWindowMode::WindowedFullscreen;
	}

	FString WindowModeSuffix;
	switch (InWindowMode)
	{
	case EWindowMode::Windowed:
	{
		WindowModeSuffix = TEXT("w");
	} break;
	case EWindowMode::WindowedFullscreen:
	{
		WindowModeSuffix = TEXT("wf");
	} break;
	case EWindowMode::Fullscreen:
	{
		WindowModeSuffix = TEXT("f");
	} break;
	}

	FString NewValue = FString::Printf(TEXT("%dx%d%s"), InResX, InResY, *WindowModeSuffix);
	CVarSystemResolution->SetWithCurrentPriority(*NewValue);
}

void FSystemResolution::ForceRefresh()
{
	SetMonitorIndex(MonitorIndex);
	RequestResolutionChange(ResX, ResY, WindowMode);
	bForceRefresh = true;
}

bool FSystemResolution::GetRequestedResolution(uint32& OutResX, uint32& OutResY, EWindowMode::Type& InOutWindowMode, int32& OutMonitorIndex)
{
	OutMonitorIndex = CVarMonitorIndex->GetInt();
	return ParseResolution(*CVarSystemResolution->GetString(), OutResX, OutResY, InOutWindowMode);
}

bool FSystemResolution::ParseResolution(const TCHAR* InResolution, uint32& OutResX, uint32& OutResY, EWindowMode::Type& InOutWindowMode)
{
	if(*InResolution)
	{
		FString CmdString(InResolution);
		CmdString = CmdString.TrimStartAndEnd().ToLower();

		//Retrieve the X dimensional value
		const uint32 X = static_cast<uint32>(FMath::Max(FCString::Atof(*CmdString), 0.0f));

		// Determine whether the user has entered a resolution and extract the Y dimension.
		FString YString;

		// Find separator between values (Example of expected format: 1280x768)
		const TCHAR* YValue = NULL;
		if(FCString::Strchr(*CmdString,'x'))
		{
			YValue = const_cast<TCHAR*> (FCString::Strchr(*CmdString,'x')+1);
			YString = YValue;
			// Remove any whitespace from the end of the string
			YString = YString.TrimStartAndEnd();
		}

		// If the Y dimensional value exists then setup to use the specified resolution.
		uint32 Y = 0;
		if ( YValue && YString.Len() > 0 )
		{
			// See if there is a fullscreen flag on the end
			FString FullScreenChar = YString.Mid(YString.Len() - 1);
			FString WindowFullScreenChars = YString.Mid(YString.Len() - 2);
			EWindowMode::Type WindowMode = InOutWindowMode;
			if (!FullScreenChar.IsNumeric())
			{
				int StringTripLen = 0;

				if (WindowFullScreenChars == TEXT("wf"))
				{
					WindowMode = EWindowMode::WindowedFullscreen;
					StringTripLen = 2;
				}
				else if (FullScreenChar == TEXT("f"))
				{
					WindowMode = EWindowMode::Fullscreen;
					StringTripLen = 1;
				}
				else if (FullScreenChar == TEXT("w"))
				{
					WindowMode = EWindowMode::Windowed;
					StringTripLen = 1;
				}

				YString.LeftInline(YString.Len() - StringTripLen, EAllowShrinking::No);
				YString.TrimStartAndEndInline();
			}

			if (YString.IsNumeric())
			{
				Y = static_cast<uint32>(FMath::Max(FCString::Atof(YValue), 0.0f));
				OutResX = X;
				OutResY = Y;
				InOutWindowMode = WindowMode;
				return true;
			}
		}
	}
	return false;
}
