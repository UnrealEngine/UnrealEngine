// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "CaptureManagerSettings.generated.h"


UCLASS(config = Editor, defaultconfig)
class CAPTUREMANAGERSETTINGS_API UCaptureManagerSettings : public UObject
{
public:
	GENERATED_BODY()

	void Initialize();

	/** Default location to where the converted data will be stored. It can be overriden when configuring the Ingest Job. */
	UPROPERTY(config, EditAnywhere, Category = "Conversion")
	FDirectoryPath DefaultConversionDirectory;

	/** Option to clean the converted data after the Ingest process. */
	UPROPERTY(config, EditAnywhere, Category = "Conversion")
	bool bShouldCleanConversionDirectory = true;

	/** Location where the take data downloaded from the device will be stored. */
	UPROPERTY(config, EditAnywhere, Category = "Conversion")
	FDirectoryPath DownloadDirectory;

	/** Option to enable a third party encoder instead of the engine media readers and writers. */
	UPROPERTY(config, EditAnywhere, Category = "Conversion")
	bool bEnableThirdPartyEncoder = false;

	/** Location to the third party encoder executable. */
	UPROPERTY(config, EditAnywhere, Category = "Conversion", 
			  meta = (EditCondition = "bEnableThirdPartyEncoder", EditConditionHides))
	FFilePath ThirdPartyEncoder;

	/** Custom video command arguments to be used for executing the third party encoder.
	 * NOTE: Leave empty to use the arguments generated from the Job settings.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Conversion",
			  meta = (EditCondition = "bEnableThirdPartyEncoder", EditConditionHides))
	FString CustomVideoCommandArguments;

	/** Custom audio command arguments to be used for executing the third party encoder. 
	 * NOTE: Leave empty to use the arguments generated from the Job settings.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Conversion",
			  meta = (EditCondition = "bEnableThirdPartyEncoder", EditConditionHides))
	FString CustomAudioCommandArguments;

private:

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;

	void InitializeValuesIfNotSet();
};