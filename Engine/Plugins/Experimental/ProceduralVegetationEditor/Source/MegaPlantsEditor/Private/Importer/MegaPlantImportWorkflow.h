// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Workflows/FabWorkflow.h"

class FMegaPlantImportWorkflow : public IFabWorkflow
{
public:
	FMegaPlantImportWorkflow(const FString& InAssetId, const FString& InAssetName, const FString& InDownloadUrl);

	virtual void Execute() override;

protected:
	virtual void DownloadContent() override;
	virtual void ImportContent(const TArray<FString>& SourceFiles) override;

	virtual void OnContentDownloadProgress(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats) override;
	virtual void OnContentDownloadComplete(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats) override;

private:
	TSharedPtr<FFabDownloadRequest> DownloadRequest;
};
