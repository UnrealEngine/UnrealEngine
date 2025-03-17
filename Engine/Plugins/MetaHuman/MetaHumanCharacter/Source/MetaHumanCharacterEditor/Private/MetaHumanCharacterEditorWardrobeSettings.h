// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "Internationalization/Text.h"

#include "MetaHumanCharacterEditorWardrobeSettings.generated.h"

/**
 * Configures single section of the wardrobe asset view.
 */
USTRUCT()
struct FMetaHumanCharacterEditorWardrobeAssetsSection
{
	GENERATED_BODY()

	/** Long package directory name where to look for the assets */
	UPROPERTY(EditAnywhere, Category = "Section")
	FName ContentDirectoryToMonitor;

	/** Palette slot to target when the asset from this section is added. NAME_None means auto-detect */
	UPROPERTY(EditAnywhere, Category = "Section")
	FName SlotName;
	
	/** Specifies the list of classes to look for in the given directory */
	UPROPERTY(EditAnywhere, Category = "Section")
	TArray<TSubclassOf<UObject>> ClassesToFilter;

	bool operator==(const FMetaHumanCharacterEditorWardrobeAssetsSection&) const = default;
	bool operator!=(const FMetaHumanCharacterEditorWardrobeAssetsSection&) const = default;
};

/**
 * Predefined wardrobe settings.
 */
UCLASS(Config = Editor)
class METAHUMANCHARACTEREDITOR_API UMetaHumanCharacterEditorWardrobeSettings : public UObject
{
	GENERATED_BODY()

public:
	UMetaHumanCharacterEditorWardrobeSettings();

	/** List of predefined sections to display assets from */
	UPROPERTY(Config, EditAnywhere, Category = "Wardrobe")
	TArray<FMetaHumanCharacterEditorWardrobeAssetsSection> Sections;

	/** Classes that are supported by wardrobe. If no slot is specified for the section then this will be used as a class filter */
	UPROPERTY(Config, EditAnywhere, Category = "Wardrobe")
	TArray<TSubclassOf<UObject>> SupportedClasses;

	/** Mapping between slot name (e.g. Hair, Beard) and the display name for the category */
	UPROPERTY(Config, EditAnywhere, Category = "Wardrobe")
	TMap<FName, FText> SlotNameToCategoryNameMap;

	FText SlotNameToCategoryName(const FName& InSlotName, const FText& InTextFallback = FText::GetEmpty()) const;
};
