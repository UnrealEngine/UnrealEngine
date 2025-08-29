// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Workflows/FabWorkflowFactory.h"

class FMegaPlantImportWorkflowFactory: public IFabWorkflowFactory
{
public:
	virtual const TArray<FString>& GetImportAssetTypes() override;
	virtual TSharedPtr<IFabWorkflow> Create(const FFabAssetMetadata& InImportAssetMetadata, const FString& InDownloadUrl = "") override;
};
