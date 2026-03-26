// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/InputDeviceRegistry.h"
#include "Logging/LogMacros.h"
#include "HAL/IConsoleManager.h"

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

#if !UE_BUILD_SHIPPING
	// Simulated descriptors take priority so that non-shipping tooling can override what
	// FindDescriptor returns without touching the real runtime registry.
	if (const FInputDeviceDescriptor* Simulated = Registry.SimulatedDescriptors.Find(DeviceId))
	{
		return *Simulated;
	}
#endif // !UE_BUILD_SHIPPING

	if (const FInputDeviceDescriptor* Found = Registry.Descriptors.Find(DeviceId))
	{
		return *Found;
	}
	return TOptional<FInputDeviceDescriptor>();
}

#if !UE_BUILD_SHIPPING

void FInputDeviceRegistry::SetSimulatedDescriptor(const FInputDeviceId DeviceId, const FInputDeviceDescriptor& SimulatedDescriptor)
{
	UE_LOG(LogInputDeviceRegistry, Log, TEXT("SetSimulatedDescriptor: DeviceId=%d %s"), DeviceId.GetId(), *SimulatedDescriptor.ToString());

	FInputDeviceRegistry& Registry = Get();
	FWriteScopeLock ScopeLock(Registry.Lock);
	Registry.SimulatedDescriptors.Add(DeviceId, SimulatedDescriptor);
}

void FInputDeviceRegistry::ClearSimulatedDescriptor(const FInputDeviceId DeviceId)
{
	UE_LOG(LogInputDeviceRegistry, Log, TEXT("ClearSimulatedDescriptor: DeviceId=%d"), DeviceId.GetId());

	FInputDeviceRegistry& Registry = Get();
	FWriteScopeLock ScopeLock(Registry.Lock);
	Registry.SimulatedDescriptors.Remove(DeviceId);
}

void FInputDeviceRegistry::ClearAllSimulatedDescriptors()
{
	UE_LOG(LogInputDeviceRegistry, Log, TEXT("ClearAllSimulatedDescriptors"));

	FInputDeviceRegistry& Registry = Get();
	FWriteScopeLock ScopeLock(Registry.Lock);
	Registry.SimulatedDescriptors.Reset();
}

//-----------------------------------------------------------------------------
// Non-shipping console commands
//-----------------------------------------------------------------------------

// Input.Devices.SetDeviceDesc <DeviceId> <InputDeviceName>::<HardwareDeviceIdentifier>
//   Example: Input.Devices.SetDeviceDesc 1 XInputInterface::XInputController
static FAutoConsoleCommand CmdSetSimulatedDescriptor(
	TEXT("Input.Devices.SetDeviceDesc"),
	TEXT("(Non-shipping) Simulate a device descriptor for a given device ID.\n")
	TEXT("Usage: Input.Devices.SetDeviceDesc <DeviceId> <InputDeviceName>::<HardwareDeviceIdentifier>\n")
	TEXT("Example: Input.Devices.SetDeviceDesc 1 XInputInterface::XInputController"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogInputDeviceRegistry, Warning,
				TEXT("Input.Devices.SetDeviceDesc: expected 2 arguments: <DeviceId> <InputDeviceName>::<HardwareDeviceIdentifier>"));
			return;
		}

		const int32 RawDeviceId = FCString::Atoi(*Args[0]);
		const FInputDeviceId DeviceId = FInputDeviceId::CreateFromInternalId(RawDeviceId);
		if (!DeviceId.IsValid())
		{
			UE_LOG(LogInputDeviceRegistry, Warning,
				TEXT("Input.Devices.SetDeviceDesc: DeviceId '%s' is not valid."), *Args[0]);
			return;
		}

		// Parse "InputDeviceName::HardwareDeviceIdentifier"
		FString InputDeviceName;
		FString HardwareDeviceIdentifier;
		if (!Args[1].Split(TEXT("::"), &InputDeviceName, &HardwareDeviceIdentifier))
		{
			UE_LOG(LogInputDeviceRegistry, Warning,
				TEXT("Input.Devices.SetDeviceDesc: argument '%s' is not in the expected format <InputDeviceName>::<HardwareDeviceIdentifier>"),
				*Args[1]);
			return;
		}

		FInputDeviceDescriptor Desc;
		Desc.HardwareDeviceHandle     = DeviceId;
		Desc.InputDeviceName          = FName(*InputDeviceName);
		Desc.HardwareDeviceIdentifier = FName(*HardwareDeviceIdentifier);
		FInputDeviceRegistry::SetSimulatedDescriptor(DeviceId, Desc);
	})
);

// Input.Devices.ClearSimulatedDescriptor <DeviceId>
static FAutoConsoleCommand CmdClearSimulatedDescriptor(
	TEXT("Input.Devices.ClearSimulatedDescriptor"),
	TEXT("(Non-shipping) Remove the simulated descriptor for a given device ID, restoring the real one.\n")
	TEXT("Usage: Input.Devices.ClearSimulatedDescriptor <DeviceId>"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogInputDeviceRegistry, Warning,
				TEXT("Input.Devices.ClearSimulatedDescriptor: expected 1 argument: <DeviceId>"));
			return;
		}

		const int32 RawDeviceId = FCString::Atoi(*Args[0]);
		const FInputDeviceId DeviceId = FInputDeviceId::CreateFromInternalId(RawDeviceId);
		if (!DeviceId.IsValid())
		{
			UE_LOG(LogInputDeviceRegistry, Warning,
				TEXT("Input.Devices.ClearSimulatedDescriptor: DeviceId '%s' is not valid."), *Args[0]);
			return;
		}

		FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
	})
);

// Input.Devices.ClearAllSimulatedDescriptors
static FAutoConsoleCommand CmdClearAllSimulatedDescriptors(
	TEXT("Input.Devices.ClearAllSimulatedDescriptors"),
	TEXT("(Non-shipping) Remove all simulated device descriptors, restoring real ones for all devices."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		FInputDeviceRegistry::ClearAllSimulatedDescriptors();
	})
);

#endif // !UE_BUILD_SHIPPING
