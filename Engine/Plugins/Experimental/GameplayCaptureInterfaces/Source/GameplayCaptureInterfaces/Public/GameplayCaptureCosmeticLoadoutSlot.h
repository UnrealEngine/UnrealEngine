// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameplayTagContainer.h"
#include "UObject/PrimaryAssetId.h"

#include "GameplayCaptureCosmeticLoadoutSlot.generated.h"

#define UE_API GAMEPLAYCAPTUREINTERFACES_API

/** One style chosen for a recorded item: the option picked in one of the item's style channels. */
USTRUCT()
struct FGameplayCaptureCosmeticLoadoutCustomization
{
	GENERATED_BODY()

	/** Identifies the style channel, with a tag provided by the loadout source. */
	UPROPERTY(VisibleAnywhere, Category = "Cosmetic Loadout")
	FGameplayTag ChannelTag;

	/** Identifies the option picked in the channel, with a tag provided by the loadout source. */
	UPROPERTY(VisibleAnywhere, Category = "Cosmetic Loadout")
	FGameplayTag VariantTag;

	/** Data the option carries its choice in, such as a custom color. */
	UPROPERTY(VisibleAnywhere, Category = "Cosmetic Loadout")
	FString AdditionalData;

	bool operator==(const FGameplayCaptureCosmeticLoadoutCustomization& Other) const = default;
};

/** One recorded loadout slot: which slot it is, the item equipped in it and the styles chosen for that item. */
USTRUCT()
struct FGameplayCaptureCosmeticLoadoutSlot
{
	GENERATED_BODY()

	/** Identifies the loadout slot, with a tag provided by the loadout source. */
	UPROPERTY(VisibleAnywhere, Category = "Cosmetic Loadout")
	FGameplayTag SlotTag;

	/** The equipped item definition ID. Unset when nothing is equipped in the slot. */
	UPROPERTY(VisibleAnywhere, Category = "Cosmetic Loadout")
	FPrimaryAssetId ItemId;

	/** The styles chosen for the item, one per style channel, in no particular order. */
	UPROPERTY(VisibleAnywhere, Category = "Cosmetic Loadout")
	TArray<FGameplayCaptureCosmeticLoadoutCustomization> Customizations;

	/** True if both hold the same item with the same styles. The order of the styles does not matter, since a game may read them in any order. */
	UE_API bool operator==(const FGameplayCaptureCosmeticLoadoutSlot& Other) const;
};

#undef UE_API
