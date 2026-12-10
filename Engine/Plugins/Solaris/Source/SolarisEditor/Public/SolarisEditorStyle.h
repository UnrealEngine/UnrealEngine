// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateStyle.h"

#define UE_API SOLARISEDITOR_API

/**
 * Slate style set for Solaris
 */
class FSolarisEditorStyle
{
public:

	static UE_API void Shutdown();

	/** reloads textures used by slate renderer */
	static UE_API void ReloadTextures();

	/** @return The Slate style set for Solaris */
	static UE_API const ISlateStyle& Get();

	static UE_API FName GetStyleSetName();

	static UE_API const FName BuildScriptsIconStyleName;
	static UE_API const FName BuildScriptsLoadingIconStyleName;
	static UE_API const FName BuildScriptsLoadingBaseIconStyleName;
	static UE_API const FName BuildScriptsLoadingSpinnerIconStyleName;
	static UE_API const FName BuildScriptsSuccessIconStyleName;
	static UE_API const FName BuildScriptsWarningIconStyleName;
	static UE_API const FName BuildScriptsErrorIconStyleName;
	static UE_API const FName BuildScriptsEditsNotCompiledIconStyleName;
	static UE_API const FName EditIconStyleName;
	static UE_API const FName OpenInVerseIcon;
	static UE_API const FName VerseIcon;
	static UE_API const FName VerseExplorer;
	static UE_API const FName VerseLog;
	static UE_API const FName VerseVarBackground;
	static UE_API const FName VerseErrorOutline;

private:

	static UE_API TSharedRef< class FSlateStyleSet > Create();

private:

	static UE_API TSharedPtr< class FSlateStyleSet > SolarisEditorStyleInstance;
};

#undef UE_API
