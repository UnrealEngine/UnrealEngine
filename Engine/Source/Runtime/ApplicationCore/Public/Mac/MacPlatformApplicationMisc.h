// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericPlatformApplicationMisc.h"

#define UE_API APPLICATIONCORE_API

#ifdef __OBJC__
@protocol NSObject;
#endif

typedef void (*MacApplicationExternalCb)(void);
typedef void (*MacApplicationExternalCbOneBool)(bool);

struct FMacPlatformApplicationMisc : public FGenericPlatformApplicationMisc
{
	static UE_API void PreInit();
	static UE_API void PostInit();
	static UE_API void TearDown();
	static UE_API void LoadPreInitModules();
	static UE_API class FOutputDeviceConsole* CreateConsoleOutputDevice();
	static UE_API class FOutputDeviceError* GetErrorOutputDevice();
	static UE_API class FFeedbackContext* GetFeedbackContext();
	static UE_API class GenericApplication* CreateApplication();
	static UE_API void RequestMinimize();
	static UE_API bool IsThisApplicationForeground();
	static UE_API bool IsScreensaverEnabled();
	static UE_API bool ControlScreensaver(EScreenSaverAction Action);
	static UE_API void ActivateApplication();
    static UE_API void UpdateApplicationMenu();
    static UE_API void LanguageChanged();
	static UE_API void UpdateWindowMenu();
    static UE_API void UpdateCocoaWindows();
	static UE_API struct FLinearColor GetScreenPixelColor(const FVector2D& InScreenPos, float InGamma = 1.0f);
	static UE_API float GetDPIScaleFactorAtPoint(float X, float Y);
	static bool IsHighDPIModeEnabled() { return bIsHighResolutionCapable && IsHighDPIAwarenessEnabled(); }
	static UE_API void PumpMessages(bool bFromMainLoop);
	static UE_API void ClipboardCopy(const TCHAR* Str);
	static UE_API void ClipboardPaste(class FString& Dest);
	
	static UE_API void* GetActiveWindowPtr();
	
	// MAC ONLY
	static UE_API void ProcessAsyncTasks();
	static UE_API bool IsMainThread();

	static UE_API MacApplicationExternalCb UpdateCachedMacMenuStateCb;
	static UE_API MacApplicationExternalCb PostInitMacMenuStartupCb;
	static UE_API MacApplicationExternalCbOneBool UpdateApplicationMenuCb;
	static UE_API MacApplicationExternalCbOneBool UpdateWindowMenuCb;
	static UE_API MacApplicationExternalCb LanguageChangedCb;

	static UE_API bool bChachedMacMenuStateNeedsUpdate;
	
	static UE_API bool bLanguageChanged;
    
    static UE_API bool bMacApplicationModalMode;

	static UE_API bool bIsHighResolutionCapable;

	static UE_API id<NSObject> CommandletActivity;

private:
	static UE_API bool bDisplaySleepEnabled;
};

typedef FMacPlatformApplicationMisc FPlatformApplicationMisc;

#undef UE_API
