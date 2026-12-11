// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Features/IModularFeature.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/PrimaryAssetId.h"

class SWidget;

/**
 * Modular feature: displays one or more types of cosmetic item in editor tools, with the names players know them by and, optionally, a
 * custom widget for picking one.
 *
 * Implemented by game editor modules for each type of item they can display. Editor only: nothing uses it at runtime.
 */
class IGameplayCaptureCosmeticItemDisplay : public IModularFeature
{
public:
	virtual ~IGameplayCaptureCosmeticItemDisplay() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("GameplayCaptureCosmeticItemDisplay");
		return Name;
	}

	/** True if this displays items of InItemType. */
	virtual bool DisplaysItemType(const FPrimaryAssetType& InItemType) const = 0;

	/** InItem's name as players know it, or an empty string to show its asset name. Must not load the item. */
	virtual FString GetDisplayName(const FAssetData& InItem) const = 0;

	/**
	 * A widget listing InItems, with InCurrentItem selected and a None entry if bInAllowNone, that calls InOnItemPicked with the item the
	 * user picks, or an unset ID for None. InItems are the items a loadout slot can hold that fit the recording; get their IDs from
	 * UAssetManager::GetPrimaryAssetIdForData, since items such as Blueprints can lack the tags FAssetData::GetPrimaryAssetId reads. Null to
	 * let the editor list the items by name.
	 */
	virtual TSharedPtr<SWidget> MakeItemPicker(TArray<FAssetData> InItems, const FPrimaryAssetId& InCurrentItem, bool bInAllowNone,
		TFunction<void(const FPrimaryAssetId&)> InOnItemPicked) const
	{
		return nullptr;
	}
};
