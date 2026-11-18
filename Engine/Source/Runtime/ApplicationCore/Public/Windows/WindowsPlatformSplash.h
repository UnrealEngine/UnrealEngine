// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformSplash.h"

/**
 * Windows splash implementation.
 */
struct FWindowsPlatformSplash
	: public FGenericPlatformSplash
{
	/** Show the splash screen. */
	static APPLICATIONCORE_API void Show();

	/**
	 * Show the editor splash screen before config, localization and plugins are loaded. The regular Show() call
	 * that follows applies what those change. -NoEarlySplash disables it.
	 */
	static APPLICATIONCORE_API void ShowEarly();

	/** Hide the splash screen. */
	static APPLICATIONCORE_API void Hide();

	/** Keep the splash screen up while the main window is created, and hide it when the next engine frame ends, which is when that window has first been drawn. */
	static APPLICATIONCORE_API void HideAfterMainWindowShown();

	/**
	 * Sets the progress displayed on the application icon (for startup/loading progress).
	 *
	 * @param ProgressPercent Progress value in percent.
	 */
	static APPLICATIONCORE_API void SetProgress(int ProgressPercent);

	/**
	 * Sets the text displayed on the splash screen (for startup/loading progress).
	 *
	 * @param InType Type of text to change.
	 * @param InText Text to display.
	 */
	using FGenericPlatformSplash::SetSplashText;
	static APPLICATIONCORE_API void SetSplashText( const SplashTextType::Type InType, const FText& InText );

	/** Sets the image to be assigned to the specific slot */
	static APPLICATIONCORE_API void SetSplashImage(const SplashImageType::Type InType, const TCHAR* InFilename);

	/** Registers a new licensee text. Only User types are allowed. */
	static APPLICATIONCORE_API void RegisterUserSplashText(const SplashTextType::Type InType, const FPlatformRect& InRect, ESplashTextSizeType InSize, ESplashTextBrightnessType InBrightness, ESplashTextFlags InFlags = ESplashTextFlags::None);

	/** Registers a new licensee image. Only User types are allowed. */
	static APPLICATIONCORE_API void RegisterUserSplashImage(const SplashImageType::Type InType, const FIntPoint& InPos, const TCHAR* InFilename);

	/**
	 * Return whether the splash screen is being shown or not
	 */
	static APPLICATIONCORE_API bool IsShown();
};


typedef FWindowsPlatformSplash FPlatformSplash;
