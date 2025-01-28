// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkDeviceCapability_Connection.h"
#include "LiveLinkDevice.h"
#include "Widgets/Text/STextBlock.h"


TSharedPtr<SWidget> ULiveLinkDeviceCapability_Connection::GenerateWidgetForColumn(
	const FName InColumnId,
	ULiveLinkDevice* InDevice
) const
{
	return SNew(STextBlock)
		.Text_Lambda(
			[WeakDevice = TWeakObjectPtr<ULiveLinkDevice>(InDevice)]
			()
			{
				if (ULiveLinkDevice* Device = WeakDevice.Get())
				{
					const FString HardwareId = ILiveLinkDeviceCapability_Connection::Execute_GetHardwareId(Device);
					return FText::FromString(HardwareId);
				}
				else
				{
					return FText();
				}
			}
		);
}

ILiveLinkDeviceCapability_Connection::ILiveLinkDeviceCapability_Connection()
	: ConnectionDelegate(NewObject<UConnectionDelegate>())
{
}

UConnectionDelegate* ILiveLinkDeviceCapability_Connection::GetConnectionDelegate_Implementation()
{
	return ConnectionDelegate.Get();
}

void ILiveLinkDeviceCapability_Connection::SetConnectionStatus(ELiveLinkDeviceConnectionStatus InStatus)
{
	ConnectionDelegate->ConnectionChanged.Broadcast(InStatus);
	ConnectionDelegate->ConnectionChangedDynamic.Broadcast(InStatus);
}