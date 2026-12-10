// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericWindow.h"
#include "Templates/SharedPointer.h"
#include "Mac/CocoaWindow.h"

#define UE_API APPLICATIONCORE_API

/**
 * A platform specific implementation of FGenericWindow.
 * Native Windows provide platform-specific backing for and are always owned by an SWindow.
 */
class FMacWindow : public FGenericWindow, public TSharedFromThis<FMacWindow>
{
public:
	UE_API ~FMacWindow();

	static UE_API TSharedRef< FMacWindow > Make();

	UE_API FCocoaWindow* GetWindowHandle() const;

	UE_API void Initialize( class FMacApplication* const Application, const TSharedRef< FGenericWindowDefinition >& InDefinition, const TSharedPtr< FMacWindow >& InParent, const bool bShowImmediately );
	
	UE_API void OnDisplayReconfiguration(CGDirectDisplayID Display, CGDisplayChangeSummaryFlags Flags);

	UE_API void OnWindowDidChangeScreen();

public:

	UE_API virtual void ReshapeWindow( int32 X, int32 Y, int32 Width, int32 Height ) override;

	UE_API virtual void AdjustCachedSize(FVector2D& Size) const override;

	/** Returns the captured display's mode size in exclusive fullscreen; leaves the outputs untouched otherwise. */
	UE_API bool GetExclusiveFullscreenSize(int32& OutWidth, int32& OutHeight) const;

	UE_API virtual bool GetFullScreenInfo( int32& X, int32& Y, int32& Width, int32& Height ) const override;

	UE_API virtual void MoveWindowTo ( int32 X, int32 Y ) override;

	UE_API virtual void BringToFront( bool bForce = false ) override;

	UE_API virtual void Destroy() override;

	UE_API virtual void Minimize() override;

	UE_API virtual void Maximize() override;

	UE_API virtual void Restore() override;

	UE_API virtual void Show() override;

	UE_API virtual void Hide() override;

	UE_API virtual void SetWindowMode( EWindowMode::Type NewWindowMode ) override;

	UE_API virtual EWindowMode::Type GetWindowMode() const override;

	UE_API virtual bool IsMaximized() const override;

	UE_API virtual bool IsMinimized() const override;

	UE_API virtual bool IsVisible() const override;

	UE_API virtual bool GetRestoredDimensions(int32& X, int32& Y, int32& Width, int32& Height) override;

	UE_API virtual void SetWindowFocus() override;

	UE_API virtual void SetOpacity( const float InOpacity ) override;

	UE_API virtual bool IsPointInWindow( int32 X, int32 Y ) const override;

	UE_API virtual int32 GetWindowBorderSize() const override;

	virtual void* GetOSWindowHandle() const  override { return WindowHandle; }

	UE_API virtual bool IsForegroundWindow() const override;

	UE_API virtual void SetText(const TCHAR* const Text) override;

	UE_API virtual float GetDPIScaleFactor() const override;

	UE_API virtual void SetNativeWindowButtonsVisibility(bool bVisible) override;

	UE_API bool IsRegularWindow() const;

	int32 PositionX;
	int32 PositionY;


private:

	/**
	 * Protect the constructor; only TSharedRefs of this class can be made.
	 */
	UE_API FMacWindow();

	const CGDirectDisplayID GetDisplayID() const { return DisplayID; }

	UE_API void ApplySizeAndModeChanges(int32 X, int32 Y, int32 Width, int32 Height, EWindowMode::Type WindowMode);
	UE_API void UpdateFullScreenState(bool bToggleFullScreen);
	UE_API void WaitForFullScreenTransition();

private:

	FMacApplication* OwningApplication;

	/** Mac window handle */
	FCocoaWindow* WindowHandle;

	CGDirectDisplayID DisplayID;
    
    float CachedOpacity;

	struct FWindowedModeSavedState
	{
		CGDirectDisplayID CapturedDisplayID;
		CGDisplayModeRef DesktopDisplayMode;
		int32 WindowLevel;

		FWindowedModeSavedState() : CapturedDisplayID(kCGNullDirectDisplay), DesktopDisplayMode(nullptr), WindowLevel(NSNormalWindowLevel) {}
	} WindowedModeSavedState;

	bool bIsVisible : 1;
	bool bIsClosed : 1;

	/** Whether the window is yet to have its first Show() call. This is set false after first Show(). */
	bool bIsFirstTimeVisible : 1;
    
    bool bIsMainEditorWindow : 1;
};

#undef UE_API
