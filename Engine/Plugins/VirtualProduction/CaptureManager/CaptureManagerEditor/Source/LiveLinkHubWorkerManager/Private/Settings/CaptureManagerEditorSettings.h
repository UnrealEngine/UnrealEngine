// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "Engine/DeveloperSettings.h"

#include "CaptureManagerEditorSettings.generated.h"


UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "Capture Manager"), defaultconfig)
class UCaptureManagerEditorSettings : public UDeveloperSettings
{
public:
	GENERATED_BODY()

	void Initialize();

	/** Location where the take data after the conversion process will be uploaded to. */
	UPROPERTY(config, EditAnywhere, Category = "Import")
	FDirectoryPath UploadDirectory;

	/** Content Browser location where the assets will be created. */
	UPROPERTY(config, EditAnywhere, Category = "Import", meta = (ContentDir, RelativeToGameContentDir))
	FDirectoryPath ImportDirectory;

	/** Option to automatically save the assets after the Ingest process. */
	UPROPERTY(config, EditAnywhere, Category = "Import")
	bool bAutoSaveAssets = true;

	/** Option to enable/disable the Ingest Server. */
	UPROPERTY(config, EditAnywhere, Category = "Ingest Server")
	bool bEnableIngestServer = false;

	/** Option to choose a listening port for the Ingest Server. Leave 0 for automatic selection of the port. */
	UPROPERTY(config, EditAnywhere, Category = "Ingest Server")
	uint16 IngestServerPort = 0;

private:

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;

	void ResetImportDirectory();
	void InitializeValuesIfNotSet();
};