// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/InputDeviceRegistry.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogInputDeviceRegistry, Log, All);

FInputDeviceRegistry& FInputDeviceRegistry::Get()
{
	static FInputDeviceRegistry Instance;
	return Instance;
}

bool FInputDeviceRegistry::RegisterDevice(const FInputDeviceDescriptor& Descriptor)
{
	if (!Descriptor.HardwareDeviceHandle.IsValid())
	{
		UE_LOG(LogInputDeviceRegistry, Warning, TEXT("RegisterDevice failed: HardwareDeviceHandle is not valid. %s"), *Descriptor.ToString());
		return false;
	}

	FInputDeviceRegistry& Registry = Get();
	FWriteScopeLock ScopeLock(Registry.Lock);

	UE_LOG(LogInputDeviceRegistry, Log, TEXT("RegisterDevice: %s"), *Descriptor.ToString());
	
	Registry.Descriptors.Add(Descriptor.HardwareDeviceHandle, Descriptor);
	return true;
}

void FInputDeviceRegistry::RemoveDevice(const FInputDeviceId DeviceId)
{
	UE_LOG(LogInputDeviceRegistry, Log, TEXT("RemoveDevice: DeviceId=%d"), DeviceId.GetId());
	
	FInputDeviceRegistry& Registry = Get();
	FWriteScopeLock ScopeLock(Registry.Lock);
	Registry.Descriptors.Remove(DeviceId);
}

FString FInputDeviceDescriptor::ToString() const
{
	return FString::Printf(TEXT("DeviceId=%d InputDeviceName=%s HardwareDeviceIdentifier=%s"),
		HardwareDeviceHandle.GetId(),
		*InputDeviceName.ToString(),
		*HardwareDeviceIdentifier.ToString());
}

TOptional<FInputDeviceDescriptor> FInputDeviceRegistry::FindDescriptor(const FInputDeviceId DeviceId)
{
	FInputDeviceRegistry& Registry = Get();
	FReadScopeLock ScopeLock(Registry.Lock);
	if (const FInputDeviceDescriptor* Found = Registry.Descriptors.Find(DeviceId))
	{
		return *Found;
	}
	return TOptional<FInputDeviceDescriptor>();
}
