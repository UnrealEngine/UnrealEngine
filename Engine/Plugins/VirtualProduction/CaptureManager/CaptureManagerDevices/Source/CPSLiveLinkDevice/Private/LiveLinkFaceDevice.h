// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "LiveLinkDeviceCapability_Connection.h"
#include "LiveLinkDeviceCapability_Recording.h"
#include "Misc/Optional.h"

#include "Async/TaskProgress.h"

#include "Protocol/CPSDevice.h"
#include "Customizations/ToggleConnectActionCustomization.h"
#include "Customizations/DeviceIpAddressCustomization.h"

#include "BaseIngestLiveLinkDevice.h"

#include "LiveLinkFaceDevice.generated.h"


UCLASS(BlueprintType)
class ULiveLinkFaceDeviceSettings : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Live Link Face Device")
	FString DisplayName = TEXT("Live Link Face Device");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Live Link Face Device")
	FDeviceIpAddress IpAddress;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Live Link Face Device")
	int32 Port = 14785;

	UPROPERTY(VisibleAnywhere, Category = "Live Link Face Device")
	FToggleConnectAction ConnectAction;
};


UCLASS(BlueprintType, meta = (DisplayName = "Live Link Face"))
class ULiveLinkFaceDevice final : public UBaseIngestLiveLinkDevice
	, public ILiveLinkDeviceCapability_Connection
	, public ILiveLinkDeviceCapability_Recording
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "LiveLinkFaceDeviceSettings")
	const ULiveLinkFaceDeviceSettings* GetSettings() const;

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> StaticGetSettingsClass() const override;
	virtual FText GetDisplayName() const override;
	virtual EDeviceHealth GetDeviceHealth() const override;
	virtual FText GetHealthText() const override;

	virtual void OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings) override;
	virtual void OnDeviceRemoved() override;
	//~ End ULiveLinkDevice interface

private:
	virtual FString GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const override;

	//~ Begin ULiveLinkDeviceCapability_Ingest interface
	virtual void UpdateTakeList_Implementation() override;
	virtual void RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions) override;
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

	TOptional<FTakeMetadata> ParseTake(const FString& InTakeDirectory, const FString& InTakeName);
	FTakeMetadata ParseTakeMetadata(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake);

	void FetchThumbnail(const FString& InTakeName, UE::CaptureManager::FTakeId InTakeId);
	void FetchThumbnails(TMap<FString, UE::CaptureManager::FTakeId> InNameToIdMap);

	void RemoveDownloadedTakeData(const UE::CaptureManager::FTakeId InTakeId);

	TSharedPtr<UE::CaptureManager::FCPSDevice> Device;

	mutable FCriticalSection DownloadedTakesMutex;
	TMap<UE::CaptureManager::FTakeId, FString> DownloadedTakes;

	std::atomic_bool bIsRecording = false;
	std::atomic_bool bIsConnecting = false;
};
