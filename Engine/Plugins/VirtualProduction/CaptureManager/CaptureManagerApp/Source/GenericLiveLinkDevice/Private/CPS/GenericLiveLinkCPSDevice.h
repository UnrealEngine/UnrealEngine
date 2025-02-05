// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "LiveLinkDeviceCapability_Connection.h"
#include "LiveLinkDeviceCapability_Recording.h"
#include "Misc/Optional.h"

#include "Async/TaskProgress.h"
#include "LiveLinkHubExportManager.h"

#include "CaptureDataConverter.h"

#include "CaptureCommunicationManager.h"

#include "Protocol/CPSDevice.h"
#include "Customizations/ToggleConnectActionCustomization.h"
#include "Customizations/DeviceIpAddressCustomization.h"

#include "GenericLiveLinkCPSDevice.generated.h"


UCLASS(BlueprintType)
class UGenericLiveLinkCPSDeviceSettings : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Live Link CPS Device")
	FString DisplayName = TEXT("Live Link CPS Device");

	UPROPERTY(EditAnywhere, Category = "Live Link CPS Device")
	FDeviceIpAddress IpAddress;

	UPROPERTY(EditAnywhere, Category = "Live Link CPS Device")
	uint16 Port = 14785;

	UPROPERTY(VisibleAnywhere, Category = "Live Link CPS Device")
	FToggleConnectAction ConnectAction;
};


UCLASS(BlueprintType)
class UGenericLiveLinkCPSDevice : public ULiveLinkDevice
	, public ILiveLinkDeviceCapability_Ingest
	, public ILiveLinkDeviceCapability_Connection
	, public ILiveLinkDeviceCapability_Recording
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "GenericCPSDeviceSettings")
	const UGenericLiveLinkCPSDeviceSettings* GetSettings() const;

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> StaticGetSettingsClass() const override;
	virtual FText GetDisplayName() const override;
	virtual EDeviceHealth GetDeviceHealth() const override;
	virtual FText GetHealthText() const override;

	virtual void OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings) override;
	virtual void OnDeviceRemoved() override;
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

	//~ Begin ILiveLinkDeviceCapability_Recording interface
	virtual bool StartRecording_Implementation() override;
	virtual bool StopRecording_Implementation() override;
	virtual bool IsRecording_Implementation() const override;
	//~ End ILiveLinkDeviceCapability_Recording interface

	void HandleConnectionChanged(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);
	void HandleCPSStateUpdate(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);
	void HandleCPSEvent(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);

	void OnExportProgressReport(float InProgress,
								UE::CaptureManager::FTaskProgress::FTask InTask);
	void OnExportFinished(UE::CaptureManager::TProtocolResult<void> InResult,
						  FString InTakeName,
						  UE::CaptureManager::FTakeId InTakeId,
						  TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
						  TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions);

	void ConvertData(const FString& InTakeName,
					 UE::CaptureManager::FTakeId InTakeId,
					 TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
					 TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions);

	FCaptureDataConverterResult<void> RunConversion(int32 InTakeId,
													TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions,
													TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
													FCaptureDataConverterParams& InParams);

	void UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress);
	void UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode);

	TOptional<FTakeMetadata> ParseTake(const FString& InTakeName);
	FTakeMetadata ParseTakeMetadata(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake);

	void FetchThumbnail(const FString& InTakeName, UE::CaptureManager::FTakeId InTakeId);
	void FetchThumbnails(TMap<FString, UE::CaptureManager::FTakeId> InNameToIdMap);

	struct FContext
	{
		FString TakeName;
		int32 TakeId;
		TStrongObjectPtr<const UIngestCapability_Options> IngestOptions;
		TSharedPtr<UE::CaptureManager::FTaskProgress> TaskProgress;
		UE::CaptureManager::FTaskProgress::FTask Task;
	};

	TSharedPtr<UE::CaptureManager::FCPSDevice> Device;

	TSharedPtr<FCommunicationManager> CommunicationManager;
	TWeakPtr<FUploader> Uploader;

	TMap<FGuid, FContext> ImportContexts;

	FCriticalSection Mutex;
	TMap<int32, int32> WorkerForTake;

	TMap<int32, TUniquePtr<FCaptureDataConverter>> Converters;

	FGuid DeviceGuid;

	std::atomic_bool bIsRecording = false;
	std::atomic_bool bIsConnecting = false;
};
