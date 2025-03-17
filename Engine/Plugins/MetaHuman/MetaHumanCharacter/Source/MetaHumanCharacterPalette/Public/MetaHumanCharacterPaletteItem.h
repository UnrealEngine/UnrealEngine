// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPaletteItem.generated.h"

struct FMetaHumanPaletteItemKey;

USTRUCT()
struct METAHUMANCHARACTERPALETTE_API FMetaHumanCharacterPaletteItem
{
	GENERATED_BODY()

public:
	/** Return a key for this item that must be unique within its containing palette */
	FMetaHumanPaletteItemKey GetItemKey() const;

	/** 
	 * Return a friendly name that can be displayed in the UI
	 * 
	 * If DisplayName is set, this just returns DisplayName, otherwise it will use the other 
	 * properties to generate a name.
	 */
	FText GetOrGenerateDisplayName() const;

	// These properties are kept separate instead of just having an FMetaHumanPaletteItemKey
	// property, so that we can control the editability of them individually.

	/** 
	 * The main asset this item represents, e.g. a mesh.
	 * 
	 * Marked Untracked so that this won't cause the principal asset to be cooked.
	 * 
	 * If the asset is needed at runtime, it will be referenced from the built data inside the 
	 * palette.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Character", meta=(Untracked))
	TSoftObjectPtr<class UObject> PrincipalAsset;

	/** A name used to disambiguate items that have the same PrincipalAsset */
	UPROPERTY(EditAnywhere, Category = "Character")
	FName Variation;

	/** The slot that this item targets */
	UPROPERTY(EditAnywhere, Category = "Character")
	FName SlotName;

#if WITH_EDITORONLY_DATA

	/** An optional display name to use in the editor UI */
	UPROPERTY(EditAnywhere, Category = "Character")
	FText DisplayName;

#endif // WITH_EDITORONLY_DATA
};
