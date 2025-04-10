// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanPaletteItemKey.h"
#include "MetaHumanPaletteItemPath.h"

#include "MetaHumanPipelineSlotSelection.generated.h"

/** An item selected for a slot */
USTRUCT(BlueprintType)
struct METAHUMANCHARACTERPALETTE_API FMetaHumanPipelineSlotSelection
{
	GENERATED_BODY()

public:
	FMetaHumanPipelineSlotSelection() = default;

	FMetaHumanPipelineSlotSelection(FName InSlotName, const FMetaHumanPaletteItemKey& InSelectedItem)
		: SlotName(InSlotName)
		, SelectedItem(InSelectedItem)
	{
	}

	FMetaHumanPipelineSlotSelection(const FMetaHumanPaletteItemPath& InParentItemPath, FName InSlotName, const FMetaHumanPaletteItemKey& InSelectedItem)
		: ParentItemPath(InParentItemPath)
		, SlotName(InSlotName)
		, SelectedItem(InSelectedItem)
	{
	}

	// Allow the compiler to generate default equality operations
	friend bool operator==(const FMetaHumanPipelineSlotSelection&, const FMetaHumanPipelineSlotSelection&) = default;
	friend bool operator!=(const FMetaHumanPipelineSlotSelection&, const FMetaHumanPipelineSlotSelection&) = default;

	/** Returns the full path to the selected item */
	FMetaHumanPaletteItemPath GetSelectedItemPath() const;

	/**
	 * The path to the Collection or Wardrobe Item that contains the slot referenced by SlotName.
	 * 
	 * If the slot is on the Collection itself, this path will be empty.
	 */
	UPROPERTY(EditAnywhere, Category = "Pipeline")
	FMetaHumanPaletteItemPath ParentItemPath;

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	FName SlotName;

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	FMetaHumanPaletteItemKey SelectedItem;
};
