// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorWardrobeSettings.h"

#include "GroomBindingAsset.h"
#include "ChaosClothAsset/ClothAsset.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

namespace UE::MetaHuman::Private
{
	namespace SlotName
	{
		static const FName Hair = FName("Hair");
		static const FName Outfits = FName("Top Garment");
	}

	namespace AssetCategory
	{
		static FText Grooms = LOCTEXT("AssetObserverCategoryGrooms", "Grooms");
		static FText ClothOutfits = LOCTEXT("AssetObserverCategoryClothing", "Cloth Outfits");
	}
}

UMetaHumanCharacterEditorWardrobeSettings::UMetaHumanCharacterEditorWardrobeSettings()
{
	using namespace UE::MetaHuman::Private;

	// TODO: These are placeholder sections
	Sections =
	{
		// Female hair
		{
			.ContentDirectoryToMonitor = "/CharacterPartsLite/FemaleHair/GroomBinding",
			.SlotName = SlotName::Hair,
			.ClassesToFilter = { UGroomBindingAsset::StaticClass() }
		},
		// Male Hair
		{
			.ContentDirectoryToMonitor = "/CharacterPartsLite/MaleHair/GroomBinding",
			.SlotName = SlotName::Hair,
			.ClassesToFilter = { UGroomBindingAsset::StaticClass() }
		},
		// Villager Cloth
		{
			.ContentDirectoryToMonitor = "/Game/Cloth/Villager",
			.SlotName = SlotName::Outfits,
			.ClassesToFilter = { UChaosClothAsset::StaticClass() }
		}
	};

	SupportedClasses =
	{
		UGroomBindingAsset::StaticClass(),
		UChaosClothAsset::StaticClass()
	};

	SlotNameToCategoryNameMap = 
	{
		{ SlotName::Hair, AssetCategory::Grooms},
		{ SlotName::Outfits, AssetCategory::ClothOutfits},
	};
}

FText UMetaHumanCharacterEditorWardrobeSettings::SlotNameToCategoryName(const FName& InSlotName, const FText& InTextFallback) const
{
	if (const FText* FoundText = SlotNameToCategoryNameMap.Find(InSlotName))
	{
		return *FoundText;
	}
	else
	{
		return InTextFallback;
	}
}

#undef LOCTEXT_NAMESPACE 
