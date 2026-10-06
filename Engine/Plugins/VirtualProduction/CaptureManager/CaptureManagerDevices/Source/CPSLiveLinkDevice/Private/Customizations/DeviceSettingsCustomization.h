// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "IDetailCustomization.h"

#include "LiveLinkFaceDiscovery.h"
#include "SLiveLinkFaceDiscoveryPanel.h"

class ULiveLinkDevice;
class IPropertyHandle;
class IDetailCategoryBuilder;
class SPopupErrorText;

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
	void RefreshLocalAddressOptions();
	TSharedPtr<FString> FindLocalAddressOption(const FString& InLocalAddress) const;
	FText GetLocalAddressText() const;
	void UpdateLocalAddressError(IDetailCategoryBuilder& InCategoryBuilder);

	TSharedPtr<SLiveLinkFaceDiscoveryPanel> DiscoveryPanel;
	TSharedRef<FLiveLinkFaceDiscovery> LiveLinkFaceDiscovery;

	TArray<TSharedPtr<FLiveLinkFaceDiscovery::FServer>> ListServers;

	TSharedPtr<IPropertyHandle> PortProperty;
	TSharedPtr<IPropertyHandle> IpStringProperty;
	TSharedPtr<IPropertyHandle> BindLocalAddressProperty;
	TSharedPtr<IPropertyHandle> LocalAddressProperty;
	TArray<TSharedPtr<FString>> LocalAddressOptions;
	TSharedPtr<SPopupErrorText> LocalAddressErrorWidget;

	FGuid DeviceGuid;
};

}
