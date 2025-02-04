// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "CaptureManagerEditorSettings.generated.h"


UCLASS(config = Editor, defaultconfig)
class UCaptureManagerEditorSettings : public UObject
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

private:

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;

	void ResetImportDirectory();
	void InitializeValuesIfNotSet();
};