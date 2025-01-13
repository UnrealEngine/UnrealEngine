// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/EngineSubsystem.h"
#include "Templates/SubclassOf.h"
#include "LiveLinkDeviceSubsystem.generated.h"


class ULiveLinkDevice;
class ULiveLinkDeviceCapability;


/**
 * Device repository with lifecycle notifications.
 * Facilitates cached lookups related to device and capability classes.
 */
UCLASS(BlueprintType)
class LIVELINKDEVICE_API ULiveLinkDeviceSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnLiveLinkDeviceChangedDelegate, FGuid, ULiveLinkDevice*);

	//~ Begin USubsystem interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem interface

	/**
	 * Register a newly created \c ULiveLinkDevice.
	 * @return A new GUID serving as a handle to this device.
	 */
	FGuid AddDevice(ULiveLinkDevice* InDevice);

	/** Remove a previously registered device. */
	void RemoveDevice(ULiveLinkDevice* InDevice);

	/** Remove a previously registered device by its GUID. */
	void RemoveDevice(FGuid InDeviceId);

	FOnLiveLinkDeviceChangedDelegate& OnDeviceAdded() { return OnDeviceAddedDelegate; }
	FOnLiveLinkDeviceChangedDelegate& OnDeviceRemoved() { return OnDeviceRemovedDelegate; }

	/** @return All added ULiveLinkDevice instances and their corresponding GUIDs. */
	const TMap<FGuid, TObjectPtr<ULiveLinkDevice>>& GetDeviceMap() const { return Devices; }

	/** @return All registered device capabilities. */
	const TSet<TSubclassOf<ULiveLinkDeviceCapability>>& GetKnownCapabilities() const { return KnownCapabilities; }

	/** @return All registered device classes. */
	const TSet<TSubclassOf<ULiveLinkDevice>>& GetKnownDeviceClasses() const { return KnownDeviceClasses; }

	/** @return A map from device classes to all capabilities implemented by that device class. */
	const TMultiMap<TSubclassOf<ULiveLinkDevice>, TSubclassOf<ULiveLinkDeviceCapability>>& GetCapabilitiesByDeviceClass() { return CapabilitiesByDeviceClass; }

	/** @return A map from capability classes to all device classes implementing that capability. */
	const TMultiMap<TSubclassOf<ULiveLinkDeviceCapability>, TSubclassOf<ULiveLinkDevice>>& GetDeviceClassesByCapability() { return DeviceClassesByCapability; }

	/** @return A map from device table column to capability class. */
	const TMap<FName, TSubclassOf<ULiveLinkDeviceCapability>>& GetTableColumnIdToCapability() { return TableColumnIdToCapability; }

	UFUNCTION(BlueprintPure, Category="Live Link|Devices", meta=(DeterminesOutputType="DeviceClass"))
	void GetDevicesByClass(TSubclassOf<ULiveLinkDevice> DeviceClass, TArray<ULiveLinkDevice*>& OutDevices) const;

	UFUNCTION(BlueprintPure, Category="Live Link|Devices")
	void GetDevicesByCapability(TSubclassOf<ULiveLinkDeviceCapability> Capability, TArray<ULiveLinkDevice*>& OutDevices) const;

private:
	void RegisterCapabilityClass(TSubclassOf<ULiveLinkDeviceCapability> InCapability);
	void RegisterDeviceClass(TSubclassOf<ULiveLinkDevice> InDeviceClass);

private:
	/** Devices by ID (strong references). */
	UPROPERTY()
	TMap<FGuid, TObjectPtr<ULiveLinkDevice>> Devices;

	/** Devices by class. */
	TMultiMap<TSubclassOf<ULiveLinkDevice>, ULiveLinkDevice*> DevicesByClass;

	FOnLiveLinkDeviceChangedDelegate OnDeviceAddedDelegate;
	FOnLiveLinkDeviceChangedDelegate OnDeviceRemovedDelegate;

	//////////////////////////////////////////////////////////////////////////
	// UClass/UInterface metadata
	TSet<TSubclassOf<ULiveLinkDeviceCapability>> KnownCapabilities;
	TSet<TSubclassOf<ULiveLinkDevice>> KnownDeviceClasses;
	TMultiMap<TSubclassOf<ULiveLinkDevice>, TSubclassOf<ULiveLinkDeviceCapability>> CapabilitiesByDeviceClass;
	TMultiMap<TSubclassOf<ULiveLinkDeviceCapability>, TSubclassOf<ULiveLinkDevice>> DeviceClassesByCapability;

	TMap<FName, TSubclassOf<ULiveLinkDeviceCapability>> TableColumnIdToCapability;
};
