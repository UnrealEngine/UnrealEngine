// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaSeedImportWorkflowFactory.h"

#include "MegaSeedImportWorkflow.h"

const TArray<FString>& FMegaSeedImportWorkflowFactory::GetImportAssetTypes()
{
	static TArray<FString> ImportAssetTypes{"megaseed"};
	return ImportAssetTypes;
}

TSharedPtr<IFabWorkflow> FMegaSeedImportWorkflowFactory::Create(const FFabAssetMetadata& InImportAssetMetadata, const FString& InDownloadUrl)
{
	return MakeShared<FMegaSeedImportWorkflow>(InImportAssetMetadata.AssetId, InImportAssetMetadata.AssetName, InDownloadUrl);
}
