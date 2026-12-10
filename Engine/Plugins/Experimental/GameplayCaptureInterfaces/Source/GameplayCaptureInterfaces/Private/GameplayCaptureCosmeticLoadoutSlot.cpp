// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayCaptureCosmeticLoadoutSlot.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayCaptureCosmeticLoadoutSlot)

bool FGameplayCaptureCosmeticLoadoutSlot::operator==(const FGameplayCaptureCosmeticLoadoutSlot& Other) const
{
	if (SlotTag != Other.SlotTag || ItemId != Other.ItemId || Customizations.Num() != Other.Customizations.Num())
	{
		return false;
	}

	// An item has one style per channel, so holding every style of the other, with as many styles, means holding the same styles.
	for (const FGameplayCaptureCosmeticLoadoutCustomization& Customization : Customizations)
	{
		if (!Other.Customizations.Contains(Customization))
		{
			return false;
		}
	}
	return true;
}
