// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/GenericApplication.h"

/**
 * A platform specific implementation of FNativeWindow.
 * Native windows provide platform-specific backing for and are always owned by an SWindow.
 */
 
class APPLICATIONCORE_API FWasmWindow : public FGenericWindow
{
public:
	~FWasmWindow();

	/** Create a new FAndroidWindow.
	 *
	 * @param OwnerWindow		The SlateWindow for which we are crating a backing AndroidWindow
	 * @param InParent			Parent iOS window; usually NULL.
	 */
	static TSharedRef<FWasmWindow> Make();

	
	virtual void* GetOSWindowHandle() const override { return (void*)"WasmWindow.h"; } // can NOT be NULL

	void Initialize( class FWasmApplication* const Application, const TSharedRef< FGenericWindowDefinition >& InDefinition, const TSharedPtr< FWasmWindow >& InParent, const bool bShowImmediately );

	/** Returns the rectangle of the screen the window is associated with */
	virtual bool GetFullScreenInfo( int32& X, int32& Y, int32& Width, int32& Height ) const override;

	virtual void ReshapeWindow(int32 X, int32 Y, int32 Width, int32 Height) override;

	virtual void SetOSWindowHandle(void*);

	static FPlatformRect GetScreenRect();

	static void CalculateSurfaceSize(void* InWindow, int32_t& SurfaceWidth, int32_t& SurfaceHeight);

	/** Browser main thread: keeps the fullscreen state GetWindowMode reports up to date from the page's fullscreenchange events */
	static void TrackFullscreenOnBrowserThread();


protected:
	/** @return true if the native window is currently in fullscreen mode, false otherwise */
	virtual EWindowMode::Type GetWindowMode() const override;

private:
	/**
	 * Protect the constructor; only TSharedRefs of this class can be made.
	 */
	FWasmWindow();


	FWasmApplication* OwningApplication;

	/** Store the window region size for querying whether a point lies within the window */
	int32 RegionX;
	int32 RegionY;
};
