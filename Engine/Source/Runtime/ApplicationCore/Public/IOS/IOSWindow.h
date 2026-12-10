// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/GenericApplication.h"

#define UE_API APPLICATIONCORE_API
#import <UIKit/UIKit.h>

/**
 * A platform specific implementation of FNativeWindow.
 * Native windows provide platform-specific backing for and are always owned by an SWindow.
 */
class FIOSWindow : public FGenericWindow
{
public:
	UE_API ~FIOSWindow();

	/** Create a new FIOSWindow.
	 *
	 * @param OwnerWindow		The SlateWindow for which we are crating a backing IOSWindow
	 * @param InParent			Parent iOS window; usually NULL.
	 */
	static UE_API TSharedRef<FIOSWindow> Make();

	/** Returns a rect describing the main screen */
	static UE_API FPlatformRect GetScreenRect();

	/** Returns a void pointer to the hWnd (for other apis)*/
	virtual void* GetOSWindowHandle() const override { return Window; }

	UE_API void Initialize( class FIOSApplication* const Application, const TSharedRef< FGenericWindowDefinition >& InDefinition, const TSharedPtr< FIOSWindow >& InParent, const bool bShowImmediately );

	/** Returns the rectangle of the screen the window is associated with */
	UE_API virtual bool GetFullScreenInfo( int32& X, int32& Y, int32& Width, int32& Height ) const override;

	/** Callbacks for Cvar changes "r.MobileContentScaleFactor" and "r.Mobile.DesiredResX/Y" respectively */
	static UE_API void OnScaleFactorChanged(IConsoleVariable* CVar);
	static UE_API void OnConsoleResolutionChanged(IConsoleVariable* CVar);
		
protected:
	/** @return true if the native window is currently in fullscreen mode, false otherwise */
	virtual EWindowMode::Type GetWindowMode() const override { return EWindowMode::Fullscreen; }

private:
	/**
	 * Protect the constructor; only TSharedRefs of this class can be made.
	 */
	UE_API FIOSWindow();

	FIOSApplication* OwningApplication;

	/** iOS window handle, typically, only one should ever exist */
	UIWindow *Window;

	/** Store the window region size for querying whether a point lies within the window */
	int32 RegionX;
	int32 RegionY;
};

#undef UE_API
