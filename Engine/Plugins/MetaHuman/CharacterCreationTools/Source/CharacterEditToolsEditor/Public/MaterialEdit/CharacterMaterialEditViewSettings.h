// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Attribute.h"
#include "UObject/Object.h"

#include "CharacterMaterialEditViewSettings.generated.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

enum class ECharacterUVColorPickerDisplay : uint8;

/**
 * The material edit panel's view options that persist per user (the cog menu's Expand Color Pickers, Show Color Values
 * and Show UV Sliders). They apply to every UV color picker of the panel, texture synthesis rows included.
 */
UCLASS(MinimalAPI, Config = EditorPerProjectUserSettings)
class UCharacterMaterialEditViewSettings : public UObject
{
	GENERATED_BODY()

public:
	static UE_API UCharacterMaterialEditViewSettings* Get();

	/** Sets bExpandColorPickers and saves it to the user's config. */
	UE_API void SetExpandColorPickers(bool bInExpand);

	/** Sets bShowColorValues and saves it to the user's config. */
	UE_API void SetShowColorValues(bool bInShow);

	/** Sets bShowUVSliders and saves it to the user's config. */
	UE_API void SetShowUVSliders(bool bInShow);

	UE_API ECharacterUVColorPickerDisplay GetColorPickerDisplay() const;

	/** Bound to the settings, so that every picker built with them follows the options without being rebuilt. */
	static UE_API TAttribute<ECharacterUVColorPickerDisplay> MakeColorPickerDisplayAttribute();
	static UE_API TAttribute<bool> MakeShowColorValuesAttribute();
	static UE_API TAttribute<bool> MakeShowUVSlidersAttribute();

	/** Show the UV color pickers' swatches in the panel rather than behind a color block that opens a window. */
	UPROPERTY(Config)
	bool bExpandColorPickers = false;

	/** Show each UV color picker's color as text (hex sRGB and R, G, B) that can be copied and pasted. */
	UPROPERTY(Config)
	bool bShowColorValues = false;

	/** Show the U and V sliders under each UV color picker's swatch; hidden, the swatch is all there is to pick by. */
	UPROPERTY(Config)
	bool bShowUVSliders = true;
};

#undef UE_API
