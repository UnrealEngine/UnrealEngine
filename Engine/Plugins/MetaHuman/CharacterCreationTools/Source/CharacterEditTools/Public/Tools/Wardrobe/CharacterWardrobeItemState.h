// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

// CoreUObject
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

// StructUtils
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"

// MetaHumanCharacterPalette
#include "MetaHumanPaletteItemPath.h"

#include "CharacterWardrobeItemState.generated.h"

class UCharacterMaterialEditConfig;
class UMetaHumanWardrobeItem;

/**
 * Per-item editable parameter state for the wardrobe details panel.
 *
 * Created by UCharacterWardrobeTool::UpdateItemStates() for every worn item in the collection.
 * Each instance holds the item's assembly-time InstanceParameters as an editable property bag,
 * plus a snapshot of the DefaultValues (the raw assembly parameters before any overrides) so
 * the details panel can offer a per-property reset-to-default.
 */
UCLASS(MinimalAPI)
class UCharacterWardrobeItemState : public UObject
{
	GENERATED_BODY()

public:
	/** The pipeline slot this item belongs to (e.g. Hair, Beard, Outfit). */
	UPROPERTY()
	FName SlotName;

	/** The item's path within the Collection's palette. */
	UPROPERTY()
	FMetaHumanPaletteItemPath ItemPath;

	/** The underlying Wardrobe Item asset, if resolvable. */
	UPROPERTY()
	TWeakObjectPtr<UMetaHumanWardrobeItem> WardrobeItem;

	/** Keeps the host-resolved hierarchy source alive while this item's parameters are displayed. */
	UPROPERTY(Transient)
	TObjectPtr<const UCharacterMaterialEditConfig> MaterialEditConfig;

	/**
	 * The current override InstanceParameters for this item.
	 * Exposed as FixedLayout + ShowOnlyInnerProperties so a plain IDetailsView on this object
	 * expands the bag's properties directly.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (FixedLayout, ShowOnlyInnerProperties))
	FInstancedPropertyBag InstanceParameters;

	/** The unmodified assembly parameters captured at the time the state was created, used for reset-to-default. */
	UPROPERTY()
	FInstancedPropertyBag DefaultValues;
};
