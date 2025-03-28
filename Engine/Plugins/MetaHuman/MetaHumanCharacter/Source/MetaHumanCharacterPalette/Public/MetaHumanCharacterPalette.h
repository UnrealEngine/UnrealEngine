// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanParameterMappingTable.h"

#include "HAL/CriticalSection.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/NotNull.h"
#include "StructUtils/InstancedStruct.h"

#include "MetaHumanCharacterPalette.generated.h"

struct FMetaHumanPipelineSlotSelection;
class UMetaHumanCharacterInstance;
class UMetaHumanCharacterPipeline;

/** 
 * The level of quality that the Palette content should be or was built for.
 * 
 * In future, Pipelines may be able to define their own quality levels. For now, this is a fixed list.
 */
UENUM()
enum class EMetaHumanCharacterPaletteBuildQuality : uint8
{
	/** Full, shipping quality */
	Production,
	/** Reduced quality for the purpose of quick preview while editing */
	Preview
};

/** Contains the output of the build step for all the parts targeting a specific slot on the Pipeline. */
USTRUCT()
struct FMetaHumanPartSlotBuildOutput
{
	GENERATED_BODY()

public:
	/**
	 * Key is the Item Key of the item targeting this slot.
	 *
	 * Value is a struct of this slot's assembly input type.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Build")
	TMap<FMetaHumanPaletteItemKey, FInstancedStruct> Items;
};

/** The output of the Character Pipeline's build step for a specific platform */
USTRUCT()
struct METAHUMANCHARACTERPALETTE_API FMetaHumanCharacterPaletteBuiltData
{
	GENERATED_BODY()

public:
	/** Returns true if this built data has been populated from a successful build */
	bool IsValid() const;

	/**
	 * The result of compiling the Pipeline's Parameter Mapping Table (if any) for this target
	 * platform with the Palette's pipeline parameters.
	 */
	UPROPERTY()
	FMetaHumanCompiledParameterMappingTable ParameterMappingTable;

	/** 
	 * The built data for the Palette as a whole, not relating to any particular part.
	 * 
	 * The type of this struct is determined by the Pipeline.
	 */
	UPROPERTY()
	FInstancedStruct PaletteBuildOutput;

	/** 
	 * The built data for each slot.
	 * 
	 * The key is the slot name.
	 */
	UPROPERTY()
	TMap<FName, FMetaHumanPartSlotBuildOutput> SlotBuildOutput;

	/** The level of quality this data was built for */
	UPROPERTY()
	EMetaHumanCharacterPaletteBuildQuality Quality = EMetaHumanCharacterPaletteBuildQuality::Production;
};

/** Caches data that is expensive to rebuild */
USTRUCT()
struct METAHUMANCHARACTERPALETTE_API FMetaHumanPaletteBuildCacheEntry
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FInstancedStruct CachedData;
};

#if WITH_EDITORONLY_DATA
UENUM()
enum class EMetaHumanCharacterUnpackPathMode : uint8
{
	/**
	 * Assets will be unpacked to a subfolder of the Palette's current folder.
	 * The subfolder will have the same name as the Palette.
	 *
	 * For example, when a Palette called A is at path /Game/Palettes, its assets
	 * would be unpacked to the /Game/Palettes/A folder.
	 */
	SubfolderNamedForPalette,
	/** UnpackFolderPath is a relative path from the folder containing the Palette */
	Relative,
	/** UnpackFolderPath is an absolute path */
	Absolute
};

UENUM()
enum class EMetaHumanCharacterAssetsUnpackResult : uint8
{
	Succeeded,
	Failed
};

DECLARE_DELEGATE_OneParam(FOnMetaHumanCharacterAssetsUnpacked, EMetaHumanCharacterAssetsUnpackResult /* Result */);
#endif

/** 
 * Base class for objects that can contain items targeting a Character Pipeline.
 */
UCLASS(Abstract)
class METAHUMANCHARACTERPALETTE_API UMetaHumanCharacterPalette : public UObject
{
	GENERATED_BODY()

public:

#if WITH_EDITOR
	/** 
	 * Adds an item to this palette, if there's no existing item with the same key. 
	 * 
	 * This function is guaranteed to succeed if the item's Variation is set from a call to 
	 * GenerateUniqueVariationName.
	 */
	[[nodiscard]] bool TryAddItem(const FMetaHumanCharacterPaletteItem& NewItem);

	/**
	 * Removes a single item from the palette for the given key. Returns boolean indicating
	 * success or failure of the operation.
	 */
	[[nodiscard]] bool TryRemoveItem(const FMetaHumanPaletteItemKey& ExistingKey);

	/** 
	 * Replace an existing item with a new item.
	 * 
	 * The new item is allowed to have a different item key.
	 * 
	 * The list of items is ordered, and the new item will be put at the same index as the existing
	 * item it replaces. In other words, the existing item will be overwritten in place by the new
	 * one.
	 * 
	 * If the new item's key conflicts with another item in the palette, this operation will fail.
	 * It's guaranteed to succeed if an item matching ExistingKey exists, and the new item's 
	 * Variation is set from a call to GenerateUniqueVariationName.
	 */
	[[nodiscard]] bool TryReplaceItem(const FMetaHumanPaletteItemKey& ExistingKey, const FMetaHumanCharacterPaletteItem& NewItem);

	/** 
	 * Remove all items assigned to the given slot
	 * 
	 * Returns the number of items that were removed.
	 */
	int32 RemoveAllItemsForSlot(FName SlotName);

	/** 
	 * If this palette already contains an item matching the SourceKey, generate a variation name 
	 * that doesn't match any existing item.
	 * 
	 * If there is no matching item, simply returns SourceKey's Variation.
	 */
	FName GenerateUniqueVariationName(const FMetaHumanPaletteItemKey& SourceKey) const; 
#endif
	
	/** Returns true if an item with the given key exists in this palette */
	bool ContainsItem(const FMetaHumanPaletteItemKey& Key) const;

	/** Fetches the item with the given key, if it exists */
	[[nodiscard]] bool TryFindItem(const FMetaHumanPaletteItemKey& Key, FMetaHumanCharacterPaletteItem& OutItem) const;

	/** Provides const access to the items array */
	const TArray<FMetaHumanCharacterPaletteItem>& GetItems() const
	{
		return Items;
	}

protected:
	/**
	 * The items contained in this palette.
	 * 
	 * Each item must have a unique Item Key (returned by GetItemKey) within this palette. 
	 * 
	 * This list is ordered. Operations on the list must not arbitrarily reorder it, e.g. by use 
	 * of RemoveSwap.
	 */
	UPROPERTY()
	TArray<FMetaHumanCharacterPaletteItem> Items;
};
