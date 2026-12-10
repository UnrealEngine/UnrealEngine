// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "LiveLinkDeviceCapability_Connection.h"
#include "LiveLinkDeviceCapability_Recording.h"
#include "Streaming/LiveLinkDeviceCapability_Streaming.h"
#include "Misc/Optional.h"

#include "Async/TaskProgress.h"

#include "CPSDevice.h"
#include "Customizations/ToggleConnectActionCustomization.h"
#include "Customizations/DeviceIpAddressCustomization.h"

#include "BaseIngestLiveLinkDevice.h"

#include "LiveLinkFaceDevice.generated.h"

class URtspMediaSource;
class FTransactionObjectEvent;
struct FIPv4Address;


UCLASS(BlueprintType)
class CPSLIVELINKDEVICE_API ULiveLinkFaceDeviceSettings : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()

public:

	ULiveLinkFaceDeviceSettings()
	{
		DisplayName = TEXT("Live Link Face");
	}

#if WITH_EDITOR
	/**
	 * Forwards undo/redo changes to bBindLocalAddress or LocalAddress to the owning device's OnSettingChanged().
	 * Normal details edits reach that handler through OnFinishedChangingProperties, but undo/redo does not.
	 * Revalidating the restored settings keeps the local-address error and Connect enablement in sync.
	 * Other properties and transaction events retain their existing notification behavior.
	 */
	virtual void PostTransacted(const FTransactionObjectEvent& InTransactionEvent) override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Live Link Face", DisplayName = "IP Address/Hostname")
	FDeviceIpAddress IpAddress;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Live Link Face")
	int32 Port = 14785;

	/** Bind TCP sockets to the selected local address before connecting. When disabled, sockets are not explicitly bound and the operating system chooses the local address. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Live Link Face", meta = (DisplayName = "Bind Local Address"))
	bool bBindLocalAddress = false;

	/** The local source address to bind TCP sockets to when Bind Local Address is enabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Live Link Face", meta = (EditCondition = "bBindLocalAddress"))
	FString LocalAddress;

	UPROPERTY(VisibleAnywhere, Category = "Live Link Face")
	FToggleConnectAction ConnectAction;
};


UCLASS(BlueprintType, meta = (DisplayName = "Live Link Face Device", ToolTip = "Use for ingest from the Live Link Face app and control recording"))
class CPSLIVELINKDEVICE_API ULiveLinkFaceDevice : public UBaseIngestLiveLinkDevice
	, public ILiveLinkDeviceCapability_Connection
	, public ILiveLinkDeviceCapability_Recording
	, public ILiveLinkDeviceCapability_Streaming
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "LiveLinkFaceDeviceSettings")
	const ULiveLinkFaceDeviceSettings* GetSettings() const;

	const FText& GetLocalAddressError() const { return LocalAddressError; }
	FSimpleMulticastDelegate& OnLocalAddressValidated() { return LocalAddressValidated; }

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> GetSettingsClass() const override;
	virtual EDeviceHealth GetDeviceHealth() const override;
	virtual FText GetHealthText() const override;

	virtual void OnDeviceAdded() override;
	virtual void OnDeviceRemoved() override;
	virtual void OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent) override;

	virtual TMap<TSubclassOf<ULiveLinkDeviceCapability>, TObjectPtr<UObject>> OnSaveDeviceCapabilityData() const override;
	virtual void OnLoadDeviceCapabilityData(TMap<TSubclassOf<ULiveLinkDeviceCapability>, TObjectPtr<UObject>> InCapabilityDataMap) override;
	//~ End ULiveLinkDevice interface

private:
	virtual FString GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const override;

	//~ Begin ULiveLinkDeviceCapability_Ingest interface
	virtual void RunUpdateTakeList(UIngestCapability_UpdateTakeListCallback* InCallback) override;
	virtual void RunDownloadTake(const UIngestCapability_ProcessHandle* InProcessHandle, const UIngestCapability_Options* InIngestOptions) override;
	virtual void RunConvertAndUploadTake(const UIngestCapability_ProcessHandle* InProcessHandle, const UIngestCapability_Options* InIngestOptions) override;
	virtual void CancelIngestProcess_Implementation(const UIngestCapability_ProcessHandle* InProcessHandle) override;
	//~ End ULiveLinkDeviceCapability_Ingest interface

	//~ Begin ILiveLinkDeviceCapability_Connection interface
	virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const override;
	virtual FString GetHardwareId_Implementation() const override;
	virtual bool SetHardwareId_Implementation(const FString& HardwareID) override;

protected:
	virtual bool Connect_Implementation() override;
	virtual bool Disconnect_Implementation() override;
	//~ End ILiveLinkDeviceCapability_Connection interface

	/** Override to configure device-specific properties on the RTSP media source (e.g. Path). Called during source creation. */
	virtual void ConfigureMediaSource(URtspMediaSource* InMediaSource) {}

private:
	//~ Begin ILiveLinkDeviceCapability_Recording interface
	virtual bool StartRecording_Implementation() override;
	virtual bool StopRecording_Implementation() override;
	virtual bool IsRecording_Implementation() const override;
	//~ End ILiveLinkDeviceCapability_Recording interface

	void HandleConnectionChanged(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);
	void HandleCPSStateUpdate(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);
	void HandleCPSEvent(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);

	void OnExportProgressReport(float InProgress, TStrongObjectPtr<const UIngestCapability_ProcessHandle> InProcessHandle);
	void OnExportFinished(UE::CaptureManager::TProtocolResult<void> InResult,
						  FString InTakeName,
						  TStrongObjectPtr<const UIngestCapability_ProcessHandle> InProcessHandle,
						  TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions);

	FTakeMetadata ParseTakeMetadata(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake);

	void FetchPreIngestFiles(TMap<FString, UE::CaptureManager::FTakeId> InNameToIdMap);

	void RemoveDownloadedTakeData(const UE::CaptureManager::FTakeId InTakeId);

	TSharedPtr<UE::CaptureManager::FCPSDevice> Device;

	/** Validates the local address from settings against the current adapters and updates the reported error. */
	bool ValidateLocalAddress(TOptional<FIPv4Address>& OutLocalAddress);
	FText LocalAddressError;
	FSimpleMulticastDelegate LocalAddressValidated;

	mutable FCriticalSection DownloadedTakesMutex;
	TMap<UE::CaptureManager::FTakeId, FString> DownloadedTakes;

	std::atomic_bool bIsRecording = false;
	std::atomic_bool bIsConnecting = false;
};
