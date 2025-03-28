// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "LiveLinkDeviceCapability_Connection.h"

#include "Misc/Optional.h"

#include "Async/TaskProgress.h"
#include "LiveLinkHubExportManager.h"

#include "BaseIngestLiveLinkDevice.h"

#include "MonoVideoLiveLinkDevice.generated.h"


UCLASS(BlueprintType)
class UMonoVideoLiveLinkDeviceSettings : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mono Video Live Link Device")
	FString DisplayName = TEXT("Mono Video Live Link Device");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mono Video Live Link Device")
	FDirectoryPath StoragePath;

	/** 
	 * Format of the file name that the device expects
	 *		Available tokens:
	 *			* {SlateName}
	 *			* {TakeNumber}
	 *			* {UserId}
	 *			* {Any}
	 *		Available delimiters: '_', '-', '.' 
	 * 
	 * Leave empty to parse every video file in the specified directory
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mono Video Live Link Device")
	FString FileNameFormat = TEXT("{SlateName}_{TakeNumber}_{Any}");
};


UCLASS(BlueprintType, meta = (DisplayName = "Mono Video"))
class UMonoVideoLiveLinkDevice final : public UBaseIngestLiveLinkDevice
	, public ILiveLinkDeviceCapability_Connection
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintCallable, Category = "GenericArchiveDeviceSettings")
	const UMonoVideoLiveLinkDeviceSettings* GetSettings() const;

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> StaticGetSettingsClass() const override;
	virtual FText GetDisplayName() const override;
	virtual EDeviceHealth GetDeviceHealth() const override;
	virtual FText GetHealthText() const override;

	virtual void OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~ End ULiveLinkDevice interface

private:
	virtual FString GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const override;

	//~ Begin ULiveLinkDeviceCapability_Ingest interface
	virtual void RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions) override;
	virtual void UpdateTakeList_Implementation() override;
	//~ End ULiveLinkDeviceCapability_Ingest interface

	//~ Begin ILiveLinkDeviceCapability_Connection interface
	virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const override;
	virtual FString GetHardwareId_Implementation() const override;
	virtual bool SetHardwareId_Implementation(const FString& HardwareID) override;
	virtual bool Connect_Implementation() override;
	virtual bool Disconnect_Implementation() override;
	//~ End ILiveLinkDeviceCapability_Connection interface

	bool IsVideoFile(const FString& InFileNameWithExtension);

	TOptional<FTakeMetadata> ReadTake(const FString& InCurrentVideoFile) const;

	TMap<int32, FString> FullTakePaths;
};
