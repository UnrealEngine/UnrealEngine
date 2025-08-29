// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantImportWorkflowFactory.h"

#include "MegaPlantImportWorkflow.h"

const TArray<FString>& FMegaPlantImportWorkflowFactory::GetImportAssetTypes()
{
	static TArray<FString> ImportAssetTypes{"megaplant"};
	return ImportAssetTypes;
}

TSharedPtr<IFabWorkflow> FMegaPlantImportWorkflowFactory::Create(const FFabAssetMetadata& InImportAssetMetadata, const FString& InDownloadUrl)
{
	return MakeShared<FMegaPlantImportWorkflow>(InImportAssetMetadata.AssetId, InImportAssetMetadata.AssetName, InDownloadUrl);
}
