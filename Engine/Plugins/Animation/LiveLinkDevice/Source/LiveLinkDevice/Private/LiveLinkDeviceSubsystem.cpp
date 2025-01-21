// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkDeviceSubsystem.h"
#include "Logging/StructuredLog.h"
#include "LiveLinkDevice.h"
#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceModule.h"


void ULiveLinkDeviceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Enumerate capability classes
	{
		TArray<UClass*> Capabilities;
		GetDerivedClasses(ULiveLinkDeviceCapability::StaticClass(), Capabilities);

		for (UClass* Capability : Capabilities)
		{
			UE_LOGFMT(LogLiveLinkDevice, Verbose, "Discovered device capability {Name}", Capability->GetFName());
			RegisterCapabilityClass(Capability);
		}
	}

	// Enumerate device classes
	{
		TArray<UClass*> DeviceClasses;
		GetDerivedClasses(ULiveLinkDevice::StaticClass(), DeviceClasses);

		for (UClass* DeviceClass : DeviceClasses)
		{
			UE_LOGFMT(LogLiveLinkDevice, Verbose, "Discovered device class {Name}", DeviceClass->GetFName());
			RegisterDeviceClass(DeviceClass);
		}
	}

	// Dispatch initialized calls to capability CDOs.
	for (TSubclassOf<ULiveLinkDeviceCapability>& Capability : KnownCapabilities)
	{
		ULiveLinkDeviceCapability* CapabilityCDO = Capability.GetDefaultObject();
		CapabilityCDO->OnDeviceSubsystemInitialized();
	}
}


void ULiveLinkDeviceSubsystem::Deinitialize()
{
	// Dispatch de-initializing calls to capability CDOs.
	for (TSubclassOf<ULiveLinkDeviceCapability>& Capability : KnownCapabilities)
	{
		ULiveLinkDeviceCapability* CapabilityCDO = Capability.GetDefaultObject();
		CapabilityCDO->OnDeviceSubsystemDeinitializing();
	}

	Super::Deinitialize();
}


FGuid ULiveLinkDeviceSubsystem::AddDevice(ULiveLinkDevice* InDevice)
{
	check(InDevice);

	const FGuid DeviceGuid = FGuid::NewGuid();
	UE_LOGFMT(LogLiveLinkDevice, Log,
		"ULiveLinkDeviceSubsystem: Adding device {DeviceName} with ID {DeviceGuid}.",
		InDevice->GetFName(), DeviceGuid);
	Devices.Add(DeviceGuid, InDevice);
	DevicesByClass.Add(InDevice->GetClass(), InDevice);
	OnDeviceAddedDelegate.Broadcast(DeviceGuid, InDevice);
	return DeviceGuid;
}


void ULiveLinkDeviceSubsystem::RemoveDevice(FGuid InDeviceId)
{
	if (TObjectPtr<ULiveLinkDevice>* MaybeDevice = Devices.Find(InDeviceId); ensure(MaybeDevice))
	{
		TObjectPtr<ULiveLinkDevice> Device = *MaybeDevice;
		UE_LOGFMT(LogLiveLinkDevice, Log,
			"ULiveLinkDeviceSubsystem: Removing device {DeviceName} with ID {DeviceGuid}.",
			Device->GetFName(), InDeviceId);
		DevicesByClass.Remove(Device->GetClass(), Device);
		Devices.Remove(InDeviceId);

		Device->OnDeviceRemoved();
		OnDeviceRemovedDelegate.Broadcast(InDeviceId, Device);
	}
	else
	{
		UE_LOGFMT(LogLiveLinkDevice, Error,
			"ULiveLinkDeviceSubsystem: Failed to remove device with ID {DeviceGuid}.",
			InDeviceId);
	}
}


void ULiveLinkDeviceSubsystem::RemoveDevice(ULiveLinkDevice* InDevice)
{
	check(InDevice);

	if (const FGuid* MaybeId = Devices.FindKey(InDevice); ensure(MaybeId))
	{
		const FGuid DeviceId = *MaybeId;

		UE_LOGFMT(LogLiveLinkDevice, Log,
			"ULiveLinkDeviceSubsystem: Removing device {DeviceName} with ID {DeviceGuid}.",
			InDevice->GetFName(), DeviceId);
		Devices.Remove(DeviceId);

		InDevice->OnDeviceRemoved();
		OnDeviceRemovedDelegate.Broadcast(DeviceId, InDevice);
	}
	else
	{
		UE_LOGFMT(LogLiveLinkDevice, Error,
			"ULiveLinkDeviceSubsystem: Failed to remove device {DeviceName}.",
			InDevice->GetFName());
	}
}


void ULiveLinkDeviceSubsystem::GetDevicesByClass(TSubclassOf<ULiveLinkDevice> DeviceClass, TArray<ULiveLinkDevice*>& OutDevices) const
{
	DevicesByClass.MultiFind(DeviceClass, OutDevices);
}


void ULiveLinkDeviceSubsystem::GetDevicesByCapability(TSubclassOf<ULiveLinkDeviceCapability> Capability, TArray<ULiveLinkDevice*>& OutDevices) const
{
	TArray<TSubclassOf<ULiveLinkDevice>> ClassesImplementingCapability;
	DeviceClassesByCapability.MultiFind(Capability, ClassesImplementingCapability);
	for (TSubclassOf<ULiveLinkDevice> Class : ClassesImplementingCapability)
	{
		GetDevicesByClass(Class, OutDevices);
	}
}


void ULiveLinkDeviceSubsystem::RegisterCapabilityClass(TSubclassOf<ULiveLinkDeviceCapability> InCapability)
{
	if (!ensure(InCapability))
	{
		return;
	}

	if (KnownCapabilities.Find(InCapability))
	{
		ensureMsgf(false, TEXT("Tried to register duplicate capability"));
		return;
	}

	KnownCapabilities.Add(InCapability);

	// We want to encourage shallow inheritance.
	if (InCapability->GetSuperClass() != ULiveLinkDeviceCapability::StaticClass())
	{
		UE_LOGFMT(
			LogLiveLinkDevice,
			Warning,
			"Device capability {Name} inherits from another capability; this is strongly discouraged.",
			InCapability->GetFName()
		);
	}

	ULiveLinkDeviceCapability* CapabilityCDO = InCapability->GetDefaultObject<ULiveLinkDeviceCapability>();

	for (const TPair<FName, ULiveLinkDeviceCapability::FDeviceTableColumnDesc>& ColumnDesc : CapabilityCDO->GetTableColumns())
	{
		TableColumnIdToCapability.Add(ColumnDesc.Key, InCapability);
	}
}


void ULiveLinkDeviceSubsystem::RegisterDeviceClass(TSubclassOf<ULiveLinkDevice> InDeviceClass)
{
	if (!ensure(InDeviceClass))
	{
		return;
	}

	if (KnownDeviceClasses.Find(InDeviceClass))
	{
		ensureMsgf(false, TEXT("Tried to register duplicate device class"));
		return;
	}

	KnownDeviceClasses.Add(InDeviceClass);

	for (TArray<FImplementedInterface>::TConstIterator It(InDeviceClass->Interfaces); It; ++It)
	{
		UClass* InterfaceClass = It->Class;
		if (!InterfaceClass || !InterfaceClass->IsChildOf(ULiveLinkDeviceCapability::StaticClass()))
		{
			continue;
		}

		TSubclassOf<ULiveLinkDeviceCapability> Capability = InterfaceClass;

		// All capabilities should have been enumerated prior to device classes.
		ensure(KnownCapabilities.Find(Capability));

		CapabilitiesByDeviceClass.AddUnique(InDeviceClass, Capability);
		DeviceClassesByCapability.AddUnique(Capability, InDeviceClass);
	}
}
