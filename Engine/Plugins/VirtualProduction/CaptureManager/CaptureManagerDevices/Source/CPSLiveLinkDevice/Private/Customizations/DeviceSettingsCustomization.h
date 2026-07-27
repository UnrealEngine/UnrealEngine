// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "IDetailCustomization.h"

#include "LiveLinkFaceDiscovery.h"
#include "SLiveLinkFaceDiscoveryPanel.h"

class ULiveLinkFaceDeviceSettings;
class ULiveLinkDevice;
class IPropertyHandle;

namespace UE::CaptureManager
{

class FDeviceSettingsCustomization
	: public IDetailCustomization
{
public:

	FDeviceSettingsCustomization();
	virtual ~FDeviceSettingsCustomization() override;

	//~Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	//~End IDetailCustomization interface

private:

	ULiveLinkDevice* GetDevice();

	TSharedPtr<SLiveLinkFaceDiscoveryPanel> DiscoveryPanel;
	TSharedRef<FLiveLinkFaceDiscovery> LiveLinkFaceDiscovery;

	TArray<TSharedPtr<FLiveLinkFaceDiscovery::FServer>> ListServers;

	TSharedPtr<IPropertyHandle> PortProperty;
	TSharedPtr<IPropertyHandle> IpStringProperty;

	FGuid DeviceGuid;
};

}