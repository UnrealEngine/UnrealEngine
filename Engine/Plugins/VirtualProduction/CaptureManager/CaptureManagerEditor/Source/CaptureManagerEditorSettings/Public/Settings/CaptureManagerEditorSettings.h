// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "Engine/DeveloperSettings.h"

#include "CaptureManagerEditorSettings.generated.h"

class UCaptureManagerIngestNamingTokens;
class UCaptureManagerVideoNamingTokens;
class UCaptureManagerAudioNamingTokens;
class UCaptureManagerCalibrationNamingTokens;
class UCaptureManagerLensFileNamingTokens;

UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "Capture Manager"), defaultconfig)
class CAPTUREMANAGEREDITORSETTINGS_API UCaptureManagerEditorSettings : public UDeveloperSettings
{
public:
	GENERATED_BODY()

	void Initialize();

	/** Get the import naming tokens for Capture Manager Editor. */
	TObjectPtr<const UCaptureManagerIngestNamingTokens> GetGeneralNamingTokens() const;

	/** Get the video naming tokens for Capture Manager Editor. */
	TObjectPtr<const UCaptureManagerVideoNamingTokens> GetVideoNamingTokens() const;

	/** Get the audio naming tokens for Capture Manager Editor. */
	TObjectPtr<const UCaptureManagerAudioNamingTokens> GetAudioNamingTokens() const;

	/** Get the calibration naming tokens for Capture Manager Editor. */
	TObjectPtr<const UCaptureManagerCalibrationNamingTokens> GetCalibrationNamingTokens() const;

	/** Get the calibration naming tokens for Capture Manager Editor. */
	TObjectPtr<const UCaptureManagerLensFileNamingTokens> GetLensFileNamingTokens() const;

	/** Location where the take data after the conversion process will be uploaded to. */
	UPROPERTY(config, EditAnywhere, Category = "Import")
	FDirectoryPath UploadDirectory;

	/** Content Browser location where the assets will be created. */
	UPROPERTY(config, EditAnywhere, Category = "Import", meta = (ContentDir, RelativeToGameContentDir))
	FDirectoryPath ImportDirectory;

	/** Option to automatically save the assets after the Ingest process. */
	UPROPERTY(config, EditAnywhere, Category = "Import")
	bool bAutoSaveAssets = true;

	/** Name for created Capture Data assets. */
	UPROPERTY(config, EditAnywhere, Category = "Import")
	FString CaptureDataAssetName;

	/** Name for created Image Media Source video assets. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Video")
	FString ImageSequenceAssetName;

	/** Name for created Image Media Source depth assets. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Video")
	FString DepthSequenceAssetName;

	/** Tokens compatible with video properties. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Video")
	FText VideoTokens;

	/** Name for created Soundwave assets. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Audio")
	FString SoundwaveAssetName;

	/** Tokens compatible with audio properties. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Audio")
	FText AudioTokens;

	/** Name for created Camera Calibration assets. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Calibration")
	FString CalibrationAssetName;

	/** Tokens compatible with calibration properties. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Calibration")
	FText CalibrationTokens;

	/** Name for created Lens File assets. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Calibration")
	FString LensFileAssetName;

	/** Tokens compatible with calibration properties. */
	UPROPERTY(config, EditAnywhere, Category = "Import|Calibration")
	FText LensFileTokens;

	/** Option to enable/disable the Ingest Server. */
	UPROPERTY(config, EditAnywhere, Category = "Ingest Server")
	bool bEnableIngestServer = false;

	/** Option to choose a listening port for the Ingest Server. Leave 0 for automatic selection of the port. */
	UPROPERTY(config, EditAnywhere, Category = "Ingest Server")
	uint16 IngestServerPort = 0;

	/** Tokens compatible with import properties */
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FText ImportTokens;

	/** Placeholder for a list of the automatic tokens, set from the customization. */
	UPROPERTY(VisibleAnywhere, Category = "Templates")
	FText GlobalTokens;

private:

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;

	void ResetImportDirectory();
	void InitializeValuesIfNotSet();

	/**
	* Naming tokens for Capture Manager Editor, instantiated each load based on the naming tokens class.
	* This isn't serialized to the config file, and exists here for singleton-like access.
	*/
	UPROPERTY(Instanced, Transient)
	TObjectPtr<UCaptureManagerIngestNamingTokens> GeneralNamingTokens;

	UPROPERTY(Instanced, Transient)
	TObjectPtr<UCaptureManagerVideoNamingTokens> VideoNamingTokens;

	UPROPERTY(Instanced, Transient)
	TObjectPtr<UCaptureManagerAudioNamingTokens> AudioNamingTokens;

	UPROPERTY(Instanced, Transient)
	TObjectPtr<UCaptureManagerCalibrationNamingTokens> CalibrationNamingTokens;

	UPROPERTY(Instanced, Transient)
	TObjectPtr<UCaptureManagerLensFileNamingTokens> LensFileNamingTokens;
};