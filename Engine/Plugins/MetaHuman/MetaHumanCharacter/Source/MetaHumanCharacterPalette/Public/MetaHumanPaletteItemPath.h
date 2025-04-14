// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanPaletteItemKey.h"

#include "MetaHumanPaletteItemPath.generated.h"

/** 
 * Represents the path to a Wardrobe Item within a Collection.
 * 
 * Items can contain other items, and a FMetaHumanPaletteItemKey is only unique within the 
 * Collection or Wardrobe Item it belongs to, so to address a unique item takes a sequence of
 * FMetaHumanPaletteItemKeys: one for each level of nesting.
 */
USTRUCT(BlueprintType)
struct METAHUMANCHARACTERPALETTE_API FMetaHumanPaletteItemPath
{
	GENERATED_BODY()

public:
	FMetaHumanPaletteItemPath() = default;
	explicit FMetaHumanPaletteItemPath(const FMetaHumanPaletteItemKey& InItem);
	FMetaHumanPaletteItemPath(const TArray<FMetaHumanPaletteItemKey>& InParentItems, const FMetaHumanPaletteItemKey& InItem);
	FMetaHumanPaletteItemPath(const FMetaHumanPaletteItemPath& InParentItemPath, const FMetaHumanPaletteItemKey& InItem);

	/** 
	 * In many contexts, the empty item path represents the path to the containing Collection 
	 * itself.
	 * 
	 * This constant contains the empty path to help make it explicit that a caller is referencing
	 * the Collection, as opposed to using a default-constructed path.
	 */
	static const FMetaHumanPaletteItemPath Collection;

	bool IsEmpty() const;

	int32 GetNumPathEntries() const;

	/** Index must be in the range 0 .. GetNumPathEntries() - 1, otherwise an assertion will fail. */
	FMetaHumanPaletteItemKey GetPathEntry(int32 Index) const;

	/** 
	 * Compares this path to the given path and returns true if this path contains exactly one more
	 * entry, and the other entries exactly match the given path.
	 * 
	 * For example, using filesystem syntax "/A/B/C".IsDirectChildPathOf("/A/B") would return true.
	 */
	bool IsDirectChildPathOf(const FMetaHumanPaletteItemPath& ParentPath) const;

	void Append(const FMetaHumanPaletteItemPath& PathToAppend);

	FString ToDebugString() const;

	// Allow the compiler to generate default equality operations
	friend bool operator==(const FMetaHumanPaletteItemPath&, const FMetaHumanPaletteItemPath&) = default;
	friend bool operator!=(const FMetaHumanPaletteItemPath&, const FMetaHumanPaletteItemPath&) = default;

	friend uint32 GetTypeHash(const FMetaHumanPaletteItemPath& ItemKey)
	{
		return HashCombineFast(GetTypeHash(ItemKey.ParentItems), GetTypeHash(ItemKey.Item));
	}

private:
	/** 
	 * The sequence of parent items to reach the actual item referenced by this path.
	 * 
	 * For the simple case where this path references a Wardrobe Item that is directly contained in a 
	 * Collection, with no item nesting, this array will be empty.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Character")
	TArray<FMetaHumanPaletteItemKey> ParentItems;

	/** The last item in the path */
	UPROPERTY(VisibleAnywhere, Category = "Character")
	FMetaHumanPaletteItemKey Item;
};
