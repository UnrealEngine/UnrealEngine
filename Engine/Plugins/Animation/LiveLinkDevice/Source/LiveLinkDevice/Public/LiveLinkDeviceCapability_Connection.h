// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceCapability_Connection.generated.h"


UENUM()
enum class ELiveLinkDeviceConnectionStatus : uint8
{
	Disconnected,
	Connecting,
	Connected,
	Disconnecting,
};


UINTERFACE()
class LIVELINKDEVICE_API ULiveLinkDeviceCapability_Connection : public ULiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	const FName Column_HardwareId;

	ULiveLinkDeviceCapability_Connection()
		: Column_HardwareId(RegisterTableColumn("HardwareId"))
	{
	}

	virtual SHeaderRow::FColumn::FArguments& GenerateHeaderForColumn(const FName InColumnId, SHeaderRow::FColumn::FArguments& InArgs) const override
	{
		if (InColumnId == Column_HardwareId)
		{
			return InArgs
				.DefaultLabel(FText::FromString("Hardware ID"))
				.DefaultTooltip(FText::FromString("Device hardware identifier"))
				.FillWidth(0.5f);
		}

		return Super::GenerateHeaderForColumn(InColumnId, InArgs);
	}

	virtual TSharedPtr<SWidget> GenerateWidgetForColumn(const FName InColumnId, ULiveLinkDevice* InDevice) const override;
};

DECLARE_TS_MULTICAST_DELEGATE_OneParam(FDeviceConnectionStatusChanged, ELiveLinkDeviceConnectionStatus);
UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDeviceConnectionStatusChangedDynamic, ELiveLinkDeviceConnectionStatus, InNewStatus);

UCLASS()
class LIVELINKDEVICE_API UConnectionDelegate : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Live Link Device|Connection")
	FDeviceConnectionStatusChangedDynamic ConnectionChangedDynamic;

	FDeviceConnectionStatusChanged ConnectionChanged;
};

class LIVELINKDEVICE_API ILiveLinkDeviceCapability_Connection : public ILiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	ILiveLinkDeviceCapability_Connection();

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	ELiveLinkDeviceConnectionStatus GetConnectionStatus() const;
	virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const PURE_VIRTUAL(ILiveLinkDeviceCapability_Connection::GetConnectionStatus_Implementation, return ELiveLinkDeviceConnectionStatus::Disconnected;);

	/** Retrieve hardware identifier (serial number, network endpoint, etc). */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	FString GetHardwareId() const;
	virtual FString GetHardwareId_Implementation() const PURE_VIRTUAL(ILiveLinkDeviceCapability_Connection::GetHardwareId_Implementation, return FString(););

	/** Set hardware identifier (serial number, network endpoint, etc). */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	bool SetHardwareId(const FString& HardwareID);
	virtual bool SetHardwareId_Implementation(const FString& HardwareID) PURE_VIRTUAL(ILiveLinkDeviceCapability_Connection::SetHardwareId_Implementation, return false;);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	bool Connect();
	virtual bool Connect_Implementation() PURE_VIRTUAL(ILiveLinkDeviceCapability_Connection::Connect_Implementation, return false;);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	bool Disconnect();
	virtual bool Disconnect_Implementation() PURE_VIRTUAL(ILiveLinkDeviceCapability_Connection::Disconnect_Implementation, return false;);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UConnectionDelegate* GetConnectionDelegate();

	UConnectionDelegate* GetConnectionDelegate_Implementation();

protected:

	void SetConnectionStatus(ELiveLinkDeviceConnectionStatus InStatus);

private:

	TStrongObjectPtr<UConnectionDelegate> ConnectionDelegate;
};
