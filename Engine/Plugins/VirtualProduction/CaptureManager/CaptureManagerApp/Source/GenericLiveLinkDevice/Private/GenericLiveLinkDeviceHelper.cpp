// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericLiveLinkDeviceHelper.h"

#include "Engine/Engine.h"

#include "LiveLinkDeviceSubsystem.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"

#include "Filesystem/FilesystemLiveLinkDevice.h"
#include "CPS/LiveLinkFaceDevice.h"

ULiveLinkDevice* UGenericLiveLinkDeviceHelper::CreateArchiveDevice(FString InName, FString InStoragePath) const
{
	TSubclassOf<ULiveLinkDevice> DeviceClass = UFilesystemLiveLinkDevice::StaticClass();

	ULiveLinkDeviceSubsystem* DeviceSubsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();
	ULiveLinkDevice* NewDevice = NewObject<ULiveLinkDevice>(DeviceSubsystem, DeviceClass);

	check(NewDevice->Implements<ULiveLinkDeviceCapability_Ingest>());

	const FGuid DeviceGuid = DeviceSubsystem->AddDevice(NewDevice);

	TSubclassOf<ULiveLinkDeviceSettings> SettingsClass = NewDevice->StaticGetSettingsClass();
	ULiveLinkDeviceSettings* NewSettings = NewObject<ULiveLinkDeviceSettings>(NewDevice, SettingsClass);

	UFilesystemLiveLinkDeviceSettings* DeviceSettings = CastChecked<UFilesystemLiveLinkDeviceSettings>(NewSettings);
	DeviceSettings->StoragePath.Path = MoveTemp(InStoragePath);
	DeviceSettings->DisplayName = MoveTemp(InName);

	NewDevice->OnDeviceAdded(DeviceGuid, NewSettings);

	return NewDevice;
}

ULiveLinkDevice* UGenericLiveLinkDeviceHelper::CreateNetworkDevice(FString InName, FString InIPAddress, int32 InPort) const
{
	TSubclassOf<ULiveLinkDevice> DeviceClass = ULiveLinkFaceDevice::StaticClass();

	ULiveLinkDeviceSubsystem* DeviceSubsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();
	ULiveLinkDevice* NewDevice = NewObject<ULiveLinkDevice>(DeviceSubsystem, DeviceClass);

	check(NewDevice->Implements<ULiveLinkDeviceCapability_Ingest>());

	const FGuid DeviceGuid = DeviceSubsystem->AddDevice(NewDevice);

	TSubclassOf<ULiveLinkDeviceSettings> SettingsClass = NewDevice->StaticGetSettingsClass();
	ULiveLinkDeviceSettings* NewSettings = NewObject<ULiveLinkDeviceSettings>(NewDevice, SettingsClass);

	ULiveLinkFaceDeviceSettings* DeviceSettings = CastChecked<ULiveLinkFaceDeviceSettings>(NewSettings);
	DeviceSettings->IpAddress.IpAddressString = MoveTemp(InIPAddress);
	DeviceSettings->Port = static_cast<uint16>(InPort);
	DeviceSettings->DisplayName = MoveTemp(InName);

	NewDevice->OnDeviceAdded(DeviceGuid, NewSettings);

	return NewDevice;
}