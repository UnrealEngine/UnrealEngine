// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericPlatformApplicationMisc.h"
#include "Delegates/DelegateCombinations.h"

#define UE_API APPLICATIONCORE_API

DECLARE_DELEGATE_RetVal_TwoParams(class UTexture2D*, FGetGamePadGlyphDelegate, const FGamepadKeyNames::Type&, uint32);

struct FIOSPlatformApplicationMisc : public FGenericPlatformApplicationMisc
{
	static UE_API void LoadPreInitModules();

	static UE_API class FFeedbackContext* GetFeedbackContext();
	static UE_API class FOutputDeviceError* GetErrorOutputDevice();
	static UE_API class GenericApplication* CreateApplication();
	static UE_API bool IsScreensaverEnabled();
	static UE_API bool ControlScreensaver(EScreenSaverAction Action);

	static UE_API void SetGamepadsAllowed(bool bAllowed);
	static UE_API void SetGamepadsBlockDeviceFeedback(bool bBlock);
	static UE_API void ResetGamepadAssignments();
	static UE_API void ResetGamepadAssignmentToController(int32 ControllerId);
	static UE_API bool IsControllerAssignedToGamepad(int32 ControllerId);
	static UE_API class UTexture2D* GetGamepadButtonGlyph(const FGamepadKeyNames::Type& ButtonKey, uint32 ControllerIndex);

	static UE_API void EnableMotionData(bool bEnable);
	static UE_API bool IsMotionDataEnabled();

	static UE_API void ClipboardCopy(const TCHAR* Str);
	static UE_API void ClipboardPaste(class FString& Dest);

	static UE_API EScreenPhysicalAccuracy ComputePhysicalScreenDensity(int32& ScreenDensity);
	static UE_API EScreenPhysicalAccuracy ComputePhysicalScreenDimensions(FVector2f& OutScreenDimensions, float& OutScreenSize);
	static UE_API bool GetLogicalWindowSize(bool bIncludeUserZoom, FVector2f& OutLogicalSize);

	/** Caches the main view's size in points for GetLogicalWindowSize. Call on the UI thread. */
	static void CacheViewSizeInPoints(const FVector2f& ViewSizeInPoints);

    static UE_API bool RequiresVirtualKeyboard();

    static bool HasNativeGestureRecognizer()
    {
        return true;
    }

private:
	static UE_API class FIOSApplication* CachedApplication;

	friend class FIOSGamepadUtils;
	static UE_API FGetGamePadGlyphDelegate GetGamePadGlyphDelegate;
};

typedef FIOSPlatformApplicationMisc FPlatformApplicationMisc;

#undef UE_API
