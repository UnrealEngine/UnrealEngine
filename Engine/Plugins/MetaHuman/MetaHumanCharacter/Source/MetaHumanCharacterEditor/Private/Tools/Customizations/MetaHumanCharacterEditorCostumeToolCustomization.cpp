// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorCostumeToolCustomization.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "Tools/MetaHumanCharacterEditorCostumeTools.h"
#include "Widgets/SCharacterPartsView.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Interfaces/ITargetPlatformManagerModule.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

TSharedRef<IDetailCustomization> FMetaHumanCharacterEditorCostumeToolDetailCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanCharacterEditorCostumeToolDetailCustomization>();
}

void FMetaHumanCharacterEditorCostumeToolDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	if (InDetailBuilder.GetSelectedObjects().IsEmpty())
	{
		return;
	}

	UMetaHumanCharacterEditorCostumeToolProperties* PropertiesObject = CastChecked<UMetaHumanCharacterEditorCostumeToolProperties>(InDetailBuilder.GetSelectedObjects()[0].Get());

	if (!PropertiesObject->Palette
		|| !PropertiesObject->Palette->GetPipeline()
		|| !PropertiesObject->Palette->GetPipeline()->GetSpecification())
	{
		return;
	}

	const TArray<FMetaHumanCharacterPaletteItem>& Items = PropertiesObject->Palette->GetItems();

	TMap<FName, TArray<const FMetaHumanCharacterPaletteItem*>> GroupedItems;

	for (const FMetaHumanCharacterPaletteItem& Item : Items)
	{
		GroupedItems.FindOrAdd(Item.SlotName).Add(&Item);
	}

	GroupedItems.KeySort(FNameLexicalLess());

	for (const TPair<FName, TArray<const FMetaHumanCharacterPaletteItem*>>& CurrentItemIt : GroupedItems)
	{
		// Nothing to show for a character slot
		if (CurrentItemIt.Key == UE::MetaHuman::CharacterPipelineSlots::Character)
		{
			continue;
		}

		IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory(CurrentItemIt.Key);

		for (const FMetaHumanCharacterPaletteItem* Item : CurrentItemIt.Value)
		{
			// TODO: Create proper properties detail panels
			FText AssetName = FText::FromString(*Item->PrincipalAsset.GetAssetName());
			CategoryBuilder.AddCustomRow(AssetName)
			[
				SNew(STextBlock)
				.Text(AssetName)
			];
		}
	}
}


#undef LOCTEXT_NAMESPACE
