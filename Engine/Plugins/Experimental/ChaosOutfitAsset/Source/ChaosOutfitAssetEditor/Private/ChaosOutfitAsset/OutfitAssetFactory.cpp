// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/OutfitAssetFactory.h"
#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "Dialog/SMessageDialog.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAssetFactory)

#define LOCTEXT_NAMESPACE "OutfitAssetFactory"

DEFINE_LOG_CATEGORY_STATIC(LogChaosOutfitAssetFactory, Log, All);

namespace UE::Chaos::OutfitAsset::Private
{
	static TAutoConsoleVariable<bool> CVarCreateWithEmbeddedDataflow(
		TEXT("p.ChaosOutfitAsset.CreateWithEmbeddedDataflow"),
		true,
		TEXT("Set how to create new Outfit Assets, either with embedded (default) or external (legacy) Dataflow assets.\n"));
}

UChaosOutfitAssetFactory::UChaosOutfitAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bEditorImport = true;
	bEditAfterNew = true;
	SupportedClass = UChaosOutfitAsset::StaticClass();
}

UObject* UChaosOutfitAssetFactory::FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* /*Context*/, FFeedbackContext* /*Warn*/)
{
	using namespace UE::Chaos::OutfitAsset;

	// Select the template
	TSharedRef<SMessageDialog> SelectTemplateMessageDialog = SNew(SMessageDialog)
		.Title(FText(LOCTEXT("SelectTemplateTitle", "Select an Outfit Asset Template")))
		.Message(LOCTEXT("SelectTemplateMessage", "Select a template for this newly created Outfit Asset:"))
		.Buttons(
			{
				SMessageDialog::FButton(LOCTEXT("SelectNoTemplate", "No Dataflow"))
					.SetToolTipText(LOCTEXT("SelectNoTemplateTooltip", "Don't add a Dataflow to this Outfit Asset. Useful when a Dataflow already exists."))
					.SetPrimary(false),
				SMessageDialog::FButton(LOCTEXT("SelectEmptyTemplate", "Empty Dataflow"))
					.SetToolTipText(LOCTEXT("SelectEmptyTemplateTooltip", "Add an empty Dataflow with an Outfit Asset Terminal node."))
					.SetPrimary(false),
				SMessageDialog::FButton(LOCTEXT("SelectSimpleOutfitTemplate", "Simple Outfit"))
					.SetToolTipText(LOCTEXT("SelectSimpleOutfitTemplateTooltip", "Add a Dataflow with a simple Cloth Asset aggregator graph. Allows to simulate multiple Cloth Assets from the same ChaosClothComponent."))
					.SetPrimary(true),
				SMessageDialog::FButton(LOCTEXT("SelectResizableOutfitTemplate", "Resizable Outfit"))
					.SetToolTipText(LOCTEXT("SelectResizableOutfitTemplateTooltip", "Add a Dataflow that builds a single resizable garment from multiple Cloth Assets. Body sizes will have to be provided in addition to the multiple Cloth Assets."))
					.SetPrimary(false),
				SMessageDialog::FButton(LOCTEXT("SelectResizingGraph", "Resizing Graph"))
					.SetToolTipText(LOCTEXT("SelectResizingGraphTooltip", "Resizing graph to test a resizable Outfit Asset."))
					.SetPrimary(false),
			});

	const FString* TemplatePath;
	static const FString EmptyOutfitTemplatePath(TEXT("/ChaosOutfitAsset/EmptyOutfitAssetTemplate.EmptyOutfitAssetTemplate"));
	static const FString SimpleOutfitTemplatePath(TEXT("/ChaosOutfitAsset/OutfitAssetTemplate.OutfitAssetTemplate"));
	static const FString ResizableOutfitTemplatePath(TEXT("/ChaosOutfitAsset/MakeResizableOutfitTemplate.MakeResizableOutfitTemplate"));
	static const FString ResizingOutfitTemplatePath(TEXT("/ChaosOutfitAsset/ResizeOutfitTemplate.ResizeOutfitTemplate"));
	switch (SelectTemplateMessageDialog->ShowModal())
	{
	default:
	case 0: TemplatePath = nullptr; break;  // No Dataflow
	case 1: TemplatePath = &EmptyOutfitTemplatePath; break;  // Empty Dataflow with terminal node
	case 2: TemplatePath = &SimpleOutfitTemplatePath; break;  // Simple Outfit
	case 3: TemplatePath = &ResizableOutfitTemplatePath; break;  // Resizable Outfit
	case 4: TemplatePath = &ResizingOutfitTemplatePath; break;  // Resizing Graph
	}

	// Create a new asset using the provided template path
	static const TCHAR* AssetPrefix = TEXT("OA_");
	const bool bEmbedDataflow = Private::CVarCreateWithEmbeddedDataflow.GetValueOnAnyThread();
	return UE::DataflowAssetDefinitionHelpers::FactoryCreateNew(Class, Parent, Name, Flags, TemplatePath, bEmbedDataflow, AssetPrefix);
}

FString UChaosOutfitAssetFactory::GetDefaultNewAssetName() const
{
	return FString(TEXT("OA_NewOutfitAsset"));
}

#undef LOCTEXT_NAMESPACE
