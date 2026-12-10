// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
/*=============================================================================================
	MacPlatformSplash.h: Mac platform splash screen...
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformSplash.h"

#define UE_API APPLICATIONCORE_API

/**
* Mac splash implementation 
**/
struct FMacPlatformSplash : public FGenericPlatformSplash
{
	/**
	* Show the splash screen
	*/
	static UE_API void Show();
	/**
	* Hide the splash screen
	*/
	static UE_API void Hide();

	/**
	 * Sets the text displayed on the splash screen (for startup/loading progress)
	 *
	 * @param	InType		Type of text to change
	 * @param	InText		Text to display
	 */
	using FGenericPlatformSplash::SetSplashText;
	static UE_API void SetSplashText( const SplashTextType::Type InType, const FText& InText );

	/**
	 * Return whether the splash screen is being shown or not
	 */
	static UE_API bool IsShown();
};

typedef FMacPlatformSplash FPlatformSplash;

#undef UE_API
