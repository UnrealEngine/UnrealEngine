// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetFactory.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "Dialog/SMessageDialog.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetFactory)

#define LOCTEXT_NAMESPACE "ChaosClothAssetFactory"

DEFINE_LOG_CATEGORY_STATIC(LogChaosClothAssetFactory, Log, All);

namespace UE::Chaos::ClothAsset::Private
{
	static TAutoConsoleVariable<bool> CVarCreateWithEmbeddedDataflow(
		TEXT("p.ChaosClothAsset.CreateWithEmbeddedDataflow"),
		true,
		TEXT("Set how to create new Cloth Assets, either with embedded (default) or external (legacy) Dataflow assets.\n"));
}

UChaosClothAssetFactory::UChaosClothAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bEditorImport = true;
	bEditAfterNew = true;
	SupportedClass = UChaosClothAsset::StaticClass();
}

UObject* UChaosClothAssetFactory::FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* /*Context*/, FFeedbackContext* /*Warn*/)
{
	using namespace UE::Chaos::ClothAsset;

	// Select the template
	const bool bHaveDataflowNodes = FModuleManager::Get().IsModuleLoaded(TEXT("ChaosClothAssetDataflowNodes"));
	const bool bHaveUsdDataflowNodes = FModuleManager::Get().IsModuleLoaded(TEXT("ChaosClothAssetUsdDataflowNodes"));

	TSharedRef<SMessageDialog> SelectTemplateMessageDialog = SNew(SMessageDialog)
		.Title(FText(LOCTEXT("SelectTemplateTitle", "Select a Cloth Asset Template")))
		.Message(LOCTEXT("SelectTemplateMessage", "Select a template for this newly created Cloth Asset:"))
		.Buttons(
			{
				SMessageDialog::FButton(LOCTEXT("SelectNoTemplate", "No Dataflow"))
					.SetToolTipText(LOCTEXT("SelectNoTemplateTooltip", "Don't add a Dataflow to this Cloth Asset. Useful when a Dataflow already exists."))
					.SetPrimary(!bHaveDataflowNodes),
				SMessageDialog::FButton(LOCTEXT("SelectEmptyTemplate", "Empty Dataflow"))
					.SetToolTipText(LOCTEXT("SelectEmptyTemplateTooltip", "Add an empty Dataflow graph with a Cloth Asset Terminal node.\n(Requires the ChaosClothAssetDataflowNodes plug-in.)"))
					.SetPrimary(false)
					.SetIsEnabled(bHaveDataflowNodes),
				SMessageDialog::FButton(LOCTEXT("SelectStaticMeshClothTemplate", "Static Mesh Cloth"))
					.SetToolTipText(LOCTEXT("SelectStaticMeshClothTemplateTooltip", "Add a Dataflow graph that builds a Cloth Asset from Static Meshes.\n(Requires the ChaosClothAssetDataflowNodes plug-in.)"))
					.SetPrimary(false)
					.SetIsEnabled(bHaveDataflowNodes),
				SMessageDialog::FButton(LOCTEXT("SelectSkeletalMeshClothTemplate", "Skeletal Mesh Cloth"))
					.SetToolTipText(LOCTEXT("SelectSkeletalMeshClothTemplateTooltip", "Add a Dataflow graph that builds a Cloth Asset from Skeletal Meshes.\n(Requires the ChaosClothAssetDataflowNodes plug-in.)"))
					.SetPrimary(bHaveDataflowNodes && !bHaveUsdDataflowNodes)
					.SetIsEnabled(bHaveDataflowNodes),
				SMessageDialog::FButton(LOCTEXT("SelectUsdClothTemplate", "USD Cloth"))
					.SetToolTipText(LOCTEXT("SelectUsdClothTemplateTooltip", "Add a Dataflow graph that builds a Cloth Asset from an imported USD Cloth.\n(Requires the ChaosClothAssetDataflowNodes and ChaosClothAssetUsdDataflowNodes plug-ins.)"))
					.SetPrimary(bHaveDataflowNodes && bHaveUsdDataflowNodes)
					.SetIsEnabled(bHaveDataflowNodes && bHaveUsdDataflowNodes)
			});

	const FString* TemplatePath;
	static const FString EmptyClothTemplatePath(TEXT("/ChaosClothAsset/DF_EmptyClothAssetTemplate.DF_EmptyClothAssetTemplate"));
	static const FString StaticMeshClothTemplatePath(TEXT("/ChaosClothAsset/DF_StaticMeshClothTemplate.DF_StaticMeshClothTemplate"));
	static const FString SkeletalMeshClothTemplatePath(TEXT("/ChaosClothAsset/DF_SkeletalMeshClothTemplate.DF_SkeletalMeshClothTemplate"));
	static const FString UsdClothTemplatePath(TEXT("/ChaosClothAsset/ClothAssetTemplate.ClothAssetTemplate"));

	switch (SelectTemplateMessageDialog->ShowModal())
	{
	case 0: TemplatePath = nullptr; break;  // No Dataflow
	default:  // Must use the empty dataflow to validate engine tests when the message dialog fails to display and return -1
	case 1: TemplatePath = &EmptyClothTemplatePath; break;  // Empty Dataflow with terminal node
	case 2: TemplatePath = &StaticMeshClothTemplatePath; break;  // Static Mesh Cloth
	case 3: TemplatePath = &SkeletalMeshClothTemplatePath; break;  // Skeletal Mesh Cloth
	case 4: TemplatePath = &UsdClothTemplatePath; break;  // USD Cloth
	}

	// Create a new asset using the provided template path
	static const TCHAR* AssetPrefix = TEXT("CA_");
	const bool bEmbedDataflow = Private::CVarCreateWithEmbeddedDataflow.GetValueOnAnyThread();
	return UE::DataflowAssetDefinitionHelpers::FactoryCreateNew(Class, Parent, Name, Flags, TemplatePath, bEmbedDataflow, AssetPrefix);
}

FString UChaosClothAssetFactory::GetDefaultNewAssetName() const
{
	return FString(TEXT("CA_NewChaosClothAsset"));
}

#undef LOCTEXT_NAMESPACE
