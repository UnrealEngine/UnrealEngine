// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "LiveLinkDeviceCapability_Connection.h"

#include "Misc/Optional.h"

#include "Async/TaskProgress.h"
#include "LiveLinkHubExportManager.h"

#include "CaptureDataConverter.h"

#include "CaptureCommunicationManager.h"

#include "GenericLiveLinkArchiveDevice.generated.h"


UCLASS(BlueprintType)
class UGenericLiveLinkArchiveDeviceSettings : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Live Link Archive Device")
	FString DisplayName = TEXT("Live Link Archive Device");

	UPROPERTY(EditAnywhere, Category = "Live Link Archive Device")
	FDirectoryPath StoragePath;
};


UCLASS(BlueprintType)
class UGenericLiveLinkArchiveDevice : public ULiveLinkDevice
	, public ILiveLinkDeviceCapability_Ingest
	, public ILiveLinkDeviceCapability_Connection
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "GenericArchiveDeviceSettings")
	const UGenericLiveLinkArchiveDeviceSettings* GetSettings() const;

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> StaticGetSettingsClass() const override;
	virtual FText GetDisplayName() const override;
	virtual EDeviceHealth GetDeviceHealth() const override;
	virtual FText GetHealthText() const override;

	virtual void OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings) override;
	virtual void OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~ End ULiveLinkDevice interface

private:
	//~ Begin ULiveLinkDeviceCapability_Ingest interface
	virtual void UpdateTakeListAsync_Implementation() override;
	virtual void RunIngestTakeAsync(int32 InTakeId,
									const UIngestCapability_Options* InIngestOptions) override;
	virtual void CancelIngest(int32 InTakeId) override;
	//~ End ULiveLinkDeviceCapability_Ingest interface

	//~ Begin ILiveLinkDeviceCapability_Connection interface
	virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const override;
	virtual FString GetHardwareId_Implementation() const override;
	virtual bool SetHardwareId_Implementation(const FString& HardwareID) override;
	virtual bool Connect_Implementation() override;
	virtual bool Disconnect_Implementation() override;
	//~ End ILiveLinkDeviceCapability_Connection interface

	static TOptional<FTakeMetadata> ReadTake(const FString& InCurrentTakeFile);

	FCaptureDataConverterResult<void> RunConversion(int32 InTakeId,
													TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions,
													TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
													FCaptureDataConverterParams& InParams);

	void UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress);
	void UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode);

	struct FContext
	{
		FString TakeName;
		int32 TakeId = INDEX_NONE;
		TStrongObjectPtr<const UIngestCapability_Options> IngestOptions;
		TSharedPtr<UE::CaptureManager::FTaskProgress> TaskProgress;
		UE::CaptureManager::FTaskProgress::FTask Task;
	};

	TSharedPtr<FCommunicationManager> CommunicationManager;
	TWeakPtr<FUploader> Uploader;

	TMap<FGuid, FContext> ImportContexts;
	TMap<int32, FString> RelativeTakePaths;

	FCriticalSection Mutex;
	TMap<int32, int32> WorkerForTake;

	TMap<int32, TUniquePtr<FCaptureDataConverter>> Converters;
	FTakeMetadataParser TakeMetadataParser;

	FGuid DeviceGuid;
};
