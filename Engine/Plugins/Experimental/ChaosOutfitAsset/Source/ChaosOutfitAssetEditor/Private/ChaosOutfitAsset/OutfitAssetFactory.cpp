// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/OutfitAssetFactory.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Dataflow/DataflowObject.h"
#include "Misc/PackageName.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAssetFactory)

UChaosOutfitAssetFactory::UChaosOutfitAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bEditorImport = true;
	bEditAfterNew = true;
	SupportedClass = UChaosOutfitAsset::StaticClass();
}

UObject* UChaosOutfitAssetFactory::FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* /*Context*/, FFeedbackContext* /*Warn*/)
{
	UChaosOutfitAsset* const OutfitAsset = NewObject<UChaosOutfitAsset>(Parent, Class, Name, Flags | RF_Transactional | RF_Public | RF_Standalone);
	OutfitAsset->MarkPackageDirty();

	// Create a new Dataflow asset
	const FString DataflowPath = FPackageName::GetLongPackagePath(OutfitAsset->GetOutermost()->GetName());
	const FString OutfitAssetName = OutfitAsset->GetName();
	FString DataflowName = FString(TEXT("DF_")) + (OutfitAssetName.StartsWith(TEXT("OA_")) ? OutfitAssetName.RightChop(3) : OutfitAssetName);
	FString DataflowPackageName = FPaths::Combine(DataflowPath, DataflowName);
	if (FindPackage(nullptr, *DataflowPackageName))
	{
		// If a Dataflow asset already exists with this name, make a unique name from it to avoid clobbering it
		MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(DataflowPackageName)).ToString(DataflowPackageName);
		DataflowName = FPaths::GetBaseFilename(DataflowPackageName);
	}
	UPackage* const DataflowPackage = CreatePackage(*DataflowPackageName);

	// Load the cloth template into the new Dataflow asset
	UDataflow* const Template = LoadObject<UDataflow>(DataflowPackage, TEXT("/ChaosOutfitAsset/OutfitAssetTemplate.OutfitAssetTemplate"));
	UDataflow* const Dataflow = DuplicateObject(Template, DataflowPackage, FName(DataflowName));

	Dataflow->MarkPackageDirty();

	// Notify the asset registry
	FAssetRegistryModule::AssetCreated(Dataflow);

	// Set the Dataflow to the cloth asset
	OutfitAsset->SetDataflow(Dataflow);

	return OutfitAsset;
}

FString UChaosOutfitAssetFactory::GetDefaultNewAssetName() const
{
	return FString(TEXT("OA_NewOutfitAsset"));
}
