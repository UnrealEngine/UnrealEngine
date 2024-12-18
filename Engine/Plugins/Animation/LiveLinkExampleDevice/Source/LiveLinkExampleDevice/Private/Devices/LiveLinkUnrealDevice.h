// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"
#include "LiveLinkDeviceCapability_Connection.h"
#include "LiveLinkDeviceCapability_Recording.h"
#include "OSCClient.h"
#include "LiveLinkUnrealDevice.generated.h"


UCLASS()
class ULiveLinkUnrealDeviceSettings : public ULiveLinkDeviceSettings
{
    GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Unreal Device")
	FString DisplayName = TEXT("Unreal Editor");

	UPROPERTY(EditAnywhere, Category="Unreal Device")
	FString IPAddress = TEXT("127.0.0.1");

	UPROPERTY(EditAnywhere, Category="Unreal Device")
	uint16 OSCPort = 5500;
};


UCLASS()
class ULiveLinkUnrealDevice : public ULiveLinkDevice
	, public ILiveLinkDeviceCapability_Connection
	, public ILiveLinkDeviceCapability_Recording
{
	GENERATED_BODY()

public:
	ULiveLinkUnrealDeviceSettings* GetSettings() { return CastChecked<ULiveLinkUnrealDeviceSettings>(Settings); }
	const ULiveLinkUnrealDeviceSettings* GetSettings() const { return CastChecked<ULiveLinkUnrealDeviceSettings>(Settings); }

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> StaticGetSettingsClass() const { return ULiveLinkUnrealDeviceSettings::StaticClass(); }

	virtual FText GetDisplayName() const override { return FText::FromString(GetSettings()->DisplayName); }
	virtual EDeviceHealth GetDeviceHealth() const override { return EDeviceHealth::Nominal; }
	virtual FText GetHealthText() const override { return FText::FromString("Example Health"); }

	virtual void OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings) override;
	virtual void OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~ End ULiveLinkDevice interface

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

protected:
	TUniquePtr<UE::OSC::IClientProxy> OscClient;

	bool bIsRecording;
};
