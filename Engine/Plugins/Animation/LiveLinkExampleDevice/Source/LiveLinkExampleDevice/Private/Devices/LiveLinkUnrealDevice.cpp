// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkUnrealDevice.h"
#include "ILiveLinkRecordingSessionInfo.h"
#include "Logging/StructuredLog.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Text/STextBlock.h"


IMPLEMENT_MODULE(FDefaultModuleImpl, LiveLinkExampleDevice);


DECLARE_LOG_CATEGORY_EXTERN(LogLiveLinkUnrealDevice, Log, All);

DEFINE_LOG_CATEGORY(LogLiveLinkUnrealDevice);


#define LOCTEXT_NAMESPACE "LiveLinkUnrealDevice"


namespace UE::OscCmds
{
	constexpr const TCHAR* RecordStart = TEXT("/RecordStart");
	constexpr const TCHAR* RecordStop = TEXT("/RecordStop");
}


void ULiveLinkUnrealDevice::OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings)
{
	Super::OnDeviceAdded(InDeviceGuid, InSettings);

	OscClient = UE::OSC::IClientProxy::Create(TEXT("ULiveLinkUnrealDevice"));
}


void ULiveLinkUnrealDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnSettingChanged(InPropertyChangedEvent);

	const ULiveLinkUnrealDeviceSettings* DeviceSettings = GetSettings();

	const FName ChangedPropertyName = InPropertyChangedEvent.GetPropertyName();
	static const FName AddressName = GET_MEMBER_NAME_CHECKED(ULiveLinkUnrealDeviceSettings, IPAddress);
	static const FName OSCPortName = GET_MEMBER_NAME_CHECKED(ULiveLinkUnrealDeviceSettings, OSCPort);
	if (ChangedPropertyName == AddressName || ChangedPropertyName == OSCPortName)
	{
		UE_LOGFMT(LogLiveLinkUnrealDevice, Verbose, "Device '{Name}': Changed address to {Address}:{Port}",
			DeviceSettings->DisplayName, DeviceSettings->IPAddress, DeviceSettings->OSCPort);

		FIPv4Address Address;
		ensure(FIPv4Address::Parse(DeviceSettings->IPAddress, Address));

		OscClient->SetSendIPEndpoint(FIPv4Endpoint(Address, DeviceSettings->OSCPort));
	}
}


ELiveLinkDeviceConnectionStatus ULiveLinkUnrealDevice::GetConnectionStatus_Implementation() const
{
	return ELiveLinkDeviceConnectionStatus::Disconnected;
}


FString ULiveLinkUnrealDevice::GetHardwareId_Implementation() const
{
	return GetSettings()->IPAddress;
}


bool ULiveLinkUnrealDevice::SetHardwareId_Implementation(const FString& HardwareID)
{
	return false;
}


bool ULiveLinkUnrealDevice::Connect_Implementation()
{
	return false;
}


bool ULiveLinkUnrealDevice::Disconnect_Implementation()
{
	return false;
}


bool ULiveLinkUnrealDevice::StartRecording_Implementation()
{
	if (OscClient)
	{
		ILiveLinkRecordingSessionInfo& SessionInfo = ILiveLinkRecordingSessionInfo::Get();
		OscClient->SendMessage(FOSCMessage(
			FOSCAddress(UE::OscCmds::RecordStart), {
				UE::OSC::FOSCData(SessionInfo.GetSlateName()),
				UE::OSC::FOSCData(SessionInfo.GetTakeNumber()),
				UE::OSC::FOSCData(SessionInfo.GetSessionName()),
			}));
	}

	bIsRecording = true;

	return true;
}


bool ULiveLinkUnrealDevice::StopRecording_Implementation()
{
	if (OscClient)
	{
		OscClient->SendMessage(FOSCMessage(FOSCAddress(UE::OscCmds::RecordStop), {}));
	}

	bIsRecording = false;

	return true;
}


bool ULiveLinkUnrealDevice::IsRecording_Implementation() const
{
	return bIsRecording;
}


#undef LOCTEXT_NAMESPACE
