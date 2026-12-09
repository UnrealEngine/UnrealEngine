// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceCapability_Connection.generated.h"

#define UE_API LIVELINKDEVICE_API


/** Device connection states. */
UENUM()
enum class ELiveLinkDeviceConnectionStatus : uint8
{
	Disconnected,
	Connecting,
	Connected,
	Disconnecting,
};


/** \see ILiveLinkDeviceCapability_Connection. */
UINTERFACE(MinimalAPI)
class ULiveLinkDeviceCapability_Connection : public ULiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	const FName Column_HardwareId;

	UE_API ULiveLinkDeviceCapability_Connection();

	//~ Begin ULiveLinkDeviceCapability interface
	UE_API virtual SHeaderRow::FColumn::FArguments& GenerateHeaderForColumn(
		const FName InColumnId,
		SHeaderRow::FColumn::FArguments& InArgs
	) override;

	UE_API virtual TSharedPtr<SWidget> GenerateWidgetForColumn(
		const FName InColumnId,
		const FLiveLinkDeviceWidgetArguments& InArgs,
		ULiveLinkDevice* InDevice
	) override;

	//~ End ULiveLinkDeviceCapability interface

protected:
	/** Builds the menu for the column header. */
	UE_API TSharedRef<SWidget> Header_GetMenuContent();

	/** Invokes the `Connect` method on all registered devices implementing this interface. */
	UE_API void ConnectAllDevices();

	/** Invokes the `Disconnect` method on all registered devices implementing this interface. */
	UE_API void DisconnectAllDevices();
};


DECLARE_TS_MULTICAST_DELEGATE_OneParam(FDeviceConnectionStatusChanged, ELiveLinkDeviceConnectionStatus);
UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDeviceConnectionStatusChangedDynamic, ELiveLinkDeviceConnectionStatus, InNewStatus);


UCLASS(MinimalAPI)
class UConnectionDelegate : public UObject
{
	GENERATED_BODY()

public:

	/** Dynamic delegate to be used in Blueprints. Avoid using it outside of the Game Thread. */
	UPROPERTY(EditAnywhere, Category = "Live Link Device|Connection")
	FDeviceConnectionStatusChangedDynamic ConnectionChangedDynamic;

	FDeviceConnectionStatusChanged ConnectionChanged;
};


/**
 * Status and operations relevant to devices with the concept of being (dis)connected.
 * This could be a physical hardware connection, a network connection, or something else.
 */
class ILiveLinkDeviceCapability_Connection : public ILiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	UE_API ILiveLinkDeviceCapability_Connection();

	/** Get the current connection state. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API ELiveLinkDeviceConnectionStatus GetConnectionStatus() const;
	virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const = 0;

	/** Retrieve hardware identifier (serial number, network endpoint, etc). */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API FString GetHardwareId() const;
	virtual FString GetHardwareId_Implementation() const = 0;

	/** Returns whether it's valid to call `SetHardwareId()` on this device at this time. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API bool CanSetHardwareId();
	virtual bool CanSetHardwareId_Implementation() { return false; }

	/** Set hardware identifier (serial number, network endpoint, etc). */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API bool SetHardwareId(const FString& HardwareID);
	virtual bool SetHardwareId_Implementation(const FString& HardwareID) { return false; }

	/** Attempt to establish a connection. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API bool Connect();
	virtual bool Connect_Implementation() = 0;

	/** Attempt to terminate an existing connection. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API bool Disconnect();
	virtual bool Disconnect_Implementation() = 0;

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Connection")
	UE_API UConnectionDelegate* GetConnectionDelegate();
	UE_API UConnectionDelegate* GetConnectionDelegate_Implementation();

protected:
	UE_API virtual void SetConnectionStatus(ELiveLinkDeviceConnectionStatus InStatus);

private:
	TStrongObjectPtr<UConnectionDelegate> ConnectionDelegate;
};

#undef UE_API