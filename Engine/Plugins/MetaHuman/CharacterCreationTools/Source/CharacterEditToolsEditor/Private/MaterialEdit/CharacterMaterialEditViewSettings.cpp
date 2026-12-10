// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/CharacterMaterialEditViewSettings.h"

#include "MaterialEdit/Widgets/SCharacterUVColorPicker.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditViewSettings)

UCharacterMaterialEditViewSettings* UCharacterMaterialEditViewSettings::Get()
{
	return GetMutableDefault<UCharacterMaterialEditViewSettings>();
}

void UCharacterMaterialEditViewSettings::SetExpandColorPickers(bool bInExpand)
{
	bExpandColorPickers = bInExpand;
	SaveConfig();
}

void UCharacterMaterialEditViewSettings::SetShowColorValues(bool bInShow)
{
	bShowColorValues = bInShow;
	SaveConfig();
}

void UCharacterMaterialEditViewSettings::SetShowUVSliders(bool bInShow)
{
	bShowUVSliders = bInShow;
	SaveConfig();
}

ECharacterUVColorPickerDisplay UCharacterMaterialEditViewSettings::GetColorPickerDisplay() const
{
	return bExpandColorPickers ? ECharacterUVColorPickerDisplay::Expanded : ECharacterUVColorPickerDisplay::Collapsed;
}

TAttribute<ECharacterUVColorPickerDisplay> UCharacterMaterialEditViewSettings::MakeColorPickerDisplayAttribute()
{
	return TAttribute<ECharacterUVColorPickerDisplay>::CreateLambda([]()
	{
		return Get()->GetColorPickerDisplay();
	});
}

TAttribute<bool> UCharacterMaterialEditViewSettings::MakeShowColorValuesAttribute()
{
	return TAttribute<bool>::CreateLambda([]()
	{
		return Get()->bShowColorValues;
	});
}

TAttribute<bool> UCharacterMaterialEditViewSettings::MakeShowUVSlidersAttribute()
{
	return TAttribute<bool>::CreateLambda([]()
	{
		return Get()->bShowUVSliders;
	});
}
